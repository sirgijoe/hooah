#!/usr/bin/env python3
"""Rejection-sampling fine-tuning (RFT) data builder for Hooah. Standard library only.

For every fn-style, single-turn training row of an assemble.py file it samples k replies from an
OpenAI-compatible server (vLLM), judges each one like the eval (corpus/tools/harvest.py judge_eval:
shown + hidden tests, plus the independent tests of corpus/indep/*.tsv with status "ok"), keeps the
passing replies (deduplicated by normalised code, at most --cap per task) and writes them as new
single-turn training rows. Prints and saves stats: tasks with at least one pass, pass@1, pass@k.

  # on the H100, with the tuned model served by vLLM (see training/README.md):
  python rft.py --data ~/hooah-train/data/hooah-pilot-nofm.jsonl --model hooah-4b --out ~/hooah-train/rft/rft-r1.jsonl
  python rft.py --data FILE --model NAME --out OUT --limit 20     (smoke test, 20 tasks)
  python rft.py --self-test                                        (no GPU, no network)

Resume: the per-task results go to OUT.tasks.jsonl as each task finishes. Run again with the same
--out and finished tasks are skipped; OUT and OUT.stats.json are rebuilt from that file every
time (so --cap and --keep-unclean can be changed between runs).

A kept reply must (1) pass the eval-like judge (like the eval it is judged with the writer's tests
and without its own >> lines) AND (2) pass `hua check` + `hua test` with its own >> lines, so the
new row never teaches a false test. The pass@k numbers count (1) only. Never uses eval/ files.
Judging uses the hua binary of the repo checkout (--repo, default ~/hua; build it first with
`cargo build --release`).
"""
import argparse
import collections
import concurrent.futures as cf
import json
import math
import os
import sys
import threading
import time
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import hua_judge as hj  # noqa: E402


# ---------------------------------------------------------------- server

def chat(url, model, messages, k, temperature, top_p, max_tokens, timeout, seed=None, extra=None):
    """One request with n=k. Returns a list of (text, finish_reason)."""
    body = {"model": model, "messages": messages, "n": k, "temperature": temperature, "top_p": top_p,
            "max_tokens": max_tokens, "stream": False,
            "chat_template_kwargs": {"enable_thinking": False}}  # vLLM: thinking off, as in train.py
    if seed is not None:
        body["seed"] = seed
    if extra:
        body.update(extra)
    req = urllib.request.Request(url.rstrip("/") + "/chat/completions", data=json.dumps(body).encode("utf-8"),
                                 headers={"Content-Type": "application/json", "Authorization": "Bearer none"})
    with urllib.request.urlopen(req, timeout=timeout) as r:
        data = json.loads(r.read().decode("utf-8"))
    out = []
    for c in data["choices"]:
        out.append(((c.get("message") or {}).get("content") or "", c.get("finish_reason")))
    return out


def chat_retry(tries, backoff, *a, **kw):
    last = None
    for i in range(tries):
        try:
            return chat(*a, **kw)
        except Exception as e:  # network, HTTP, bad JSON
            last = e
            time.sleep(backoff * (2 ** i))
    raise last


# ---------------------------------------------------------------- stats and output (pure)

def pass_at(n, c, k):
    """Unbiased pass@k estimate for n samples with c passes (Chen et al. 2021)."""
    if n - c < k:
        return 1.0
    return 1.0 - math.comb(n - c, k) / math.comb(n, k)


def read_state(path):
    """Latest record per task id; a truncated last line is skipped."""
    recs = collections.OrderedDict()
    if os.path.isfile(path):
        with open(path, encoding="utf-8", errors="replace") as f:
            for line in f:
                try:
                    r = json.loads(line)
                    recs[r["id"]] = r
                except (ValueError, KeyError, TypeError):
                    pass
    return recs


def pick_kept(rec, cap, keep_unclean=False):
    """The codes to keep for one task record: passing, own tests clean (unless keep_unclean),
    distinct by normalised code (the record holds distinct ones only), at most cap, in sample
    order (clean first), so the choice is not biased toward short programs."""
    out = []
    for s in rec["samples"]:
        if s["passed"] and (s["clean"] or keep_unclean):
            out.append(s["code"])
        if len(out) >= cap:
            break
    return out


def make_row(task, code, n):
    """New training row: same message format as the input (system, user, assistant = fenced block)."""
    return {"id": "%s+rft%d" % (task["id"], n),
            "messages": [{"role": "system", "content": task["system"]},
                         {"role": "user", "content": task["user"]},
                         {"role": "assistant", "content": "```hua\n%s\n```" % code.strip("\n")}],
            "fn": task["fn"], "shown": task["shown"], "hidden": task["hidden"], "source": "rft"}


def stats_of(recs):
    n_tasks = len(recs)
    if not n_tasks:
        return {"tasks": 0}
    ks = [r["n_samples"] for r in recs.values()]
    kmax = max(ks)
    p1 = sum(r["n_pass"] / r["n_samples"] for r in recs.values() if r["n_samples"]) / n_tasks
    any_pass = sum(1 for r in recs.values() if r["n_pass"] > 0)
    st = {"tasks": n_tasks, "k": kmax, "samples": sum(ks), "passed_samples": sum(r["n_pass"] for r in recs.values()),
          "tasks_with_pass": any_pass, "pass@1": round(p1, 4), "pass@k": round(any_pass / n_tasks, 4),
          "tasks_all_pass": sum(1 for r in recs.values() if r["n_samples"] and r["n_pass"] == r["n_samples"]),
          "tasks_with_clean_pass": sum(1 for r in recs.values() if r["n_clean"] > 0),
          "failure_kinds": dict(collections.Counter(k for r in recs.values() for k, v in r.get("kinds", {}).items() for _ in range(v))),
          "request_failed_tasks": 0}
    for kk in (4,):
        if kk < kmax and all(r["n_samples"] >= kk for r in recs.values()):
            st["pass@%d" % kk] = round(sum(pass_at(r["n_samples"], r["n_pass"], kk) for r in recs.values()) / n_tasks, 4)
    return st


def build_outputs(tasks_by_id, state_path, out_path, cap, keep_unclean):
    recs = read_state(state_path)
    rows, per_task = [], collections.Counter()
    for tid, rec in recs.items():
        task = tasks_by_id.get(tid)
        if task is None:
            continue
        for i, code in enumerate(pick_kept(rec, cap, keep_unclean), 1):
            rows.append(make_row(task, code, i))
            per_task[tid] += 1
    tmp = out_path + ".tmp"
    with open(tmp, "w", encoding="utf-8", newline="\n") as f:
        for r in rows:
            f.write(json.dumps(r, ensure_ascii=False) + "\n")
    os.replace(tmp, out_path)
    st = stats_of({k: v for k, v in recs.items() if k in tasks_by_id})
    st["rows_written"] = len(rows)
    st["tasks_with_rows"] = len(per_task)
    with open(out_path + ".stats.json", "w", encoding="utf-8") as f:
        json.dump(st, f, indent=2)
    return st, rows


def print_stats(st):
    if not st.get("tasks"):
        print("no finished tasks yet")
        return
    print("tasks judged: %d, samples: %d (k=%d)" % (st["tasks"], st["samples"], st["k"]))
    print("tasks with >= 1 pass: %d (%.1f%%)  <- pass@%d" % (st["tasks_with_pass"], 100 * st["pass@k"], st["k"]))
    print("pass@1 estimate: %.1f%%" % (100 * st["pass@1"]))
    if "pass@4" in st:
        print("pass@4 estimate: %.1f%%" % (100 * st["pass@4"]))
    print("tasks where every sample passed: %d" % st["tasks_all_pass"])
    print("tasks with a clean pass (own tests also pass): %d" % st["tasks_with_clean_pass"])
    print("failing samples by kind: %s" % (", ".join("%s %d" % kv for kv in sorted(st["failure_kinds"].items())) or "none"))
    print("rows written: %d (from %d tasks)" % (st["rows_written"], st["tasks_with_rows"]))


# ---------------------------------------------------------------- the run

def sample_task(a, task):
    messages = [{"role": "system", "content": task["system"]}, {"role": "user", "content": task["user"]}]
    return chat_retry(a.retries, 2.0, a.url, a.model, messages, a.k, a.temperature, a.top_p, a.max_tokens,
                      a.timeout, a.seed, a.extra)


def judge_task(a, judge, task, hidden, replies):
    """-> task record. Samples hold only distinct passing codes (by normalised code) plus counts."""
    kinds = collections.Counter()
    n_pass = n_clean = 0
    seen, samples = set(), []
    for text, finish in replies:
        r = judge.evaluate(task["id"], task["fn"], task["shown"], hidden, text, own_tests=True, truncated=(finish == "length"))
        if not r["passed"]:
            kinds[r["kind"] or "fail"] += 1
            continue
        n_pass += 1
        n_clean += r["clean"]
        norm = hj.normalize_code(r["code"])
        if norm in seen:
            continue
        seen.add(norm)
        samples.append({"passed": True, "clean": r["clean"], "code": r["code"]})
    # clean ones first, so a --cap never prefers an unclean duplicate-shaped sample
    samples.sort(key=lambda s: not s["clean"])
    return {"id": task["id"], "n_samples": len(replies), "n_pass": n_pass, "n_clean": n_clean,
            "kinds": dict(kinds), "samples": samples}


def run(a):
    tasks, skipped = hj.load_tasks(a.data)
    if not tasks:
        hj.die("no usable rows in %s (%s)" % (a.data, skipped))
    indep, n_used, n_ign = ({}, 0, 0)
    if not a.no_indep:
        indep, n_used, n_ign = hj.load_indep(a.indep_dir or os.path.join(os.path.expanduser(a.repo), "corpus", "indep"))
    print("input: %d usable tasks; skipped rows: %s" % (len(tasks), dict(skipped) or "none"))
    print("independent tests: %d ok lines for %d ids (%d lines with another status ignored)" % (n_used, len(indep), n_ign))
    state_path = a.out + ".tasks.jsonl"
    done = set(read_state(state_path))
    todo = [t for t in tasks if t["id"] not in done]
    if a.limit is not None:
        already = len(done & {t["id"] for t in tasks})
        todo = todo[:max(0, a.limit - already)] if a.limit_total else todo[:a.limit]
    print("already finished: %d, to do now: %d" % (len(done & {t["id"] for t in tasks}), len(todo)))
    tasks_by_id = {t["id"]: t for t in tasks}
    os.makedirs(os.path.dirname(os.path.abspath(a.out)) or ".", exist_ok=True)
    if todo:
        judge = hj.Judge(a.repo, hua=a.hua, time_limit=a.judge_time_limit, build=False)
        if os.path.isfile(state_path) and os.path.getsize(state_path):
            with open(state_path, "rb+") as f:  # a killed run can leave a cut last line
                f.seek(-1, os.SEEK_END)
                if f.read(1) != b"\n":
                    f.write(b"\n")
        lock = threading.Lock()
        counts = collections.Counter()
        t0 = time.time()
        try:
            with open(state_path, "a", encoding="utf-8", newline="\n") as sf, \
                    cf.ThreadPoolExecutor(max_workers=a.concurrency) as req_pool, \
                    cf.ThreadPoolExecutor(max_workers=a.judge_workers) as jpool:
                sample_futs = {req_pool.submit(sample_task, a, t): t for t in todo}
                judge_futs = {}
                pending = set(sample_futs)
                try:
                    while pending:
                        finished, pending = cf.wait(pending, return_when=cf.FIRST_COMPLETED)
                        for fut in finished:
                            if fut in sample_futs:
                                task = sample_futs[fut]
                                try:
                                    replies = fut.result()
                                except Exception as e:
                                    counts["request_failed"] += 1
                                    print("%s: request failed after retries (%s: %s); left for the next run"
                                          % (task["id"], type(e).__name__, e), file=sys.stderr)
                                    continue
                                if not replies:
                                    counts["request_failed"] += 1
                                    continue
                                jf = jpool.submit(judge_task, a, judge, task, hj.with_indep(task, indep), replies)
                                judge_futs[jf] = task
                                pending.add(jf)
                            else:
                                task = judge_futs[fut]
                                try:
                                    rec = fut.result()
                                except Exception as e:
                                    counts["judge_failed"] += 1
                                    print("%s: judging failed (%s: %s)" % (task["id"], type(e).__name__, e), file=sys.stderr)
                                    continue
                                with lock:
                                    sf.write(json.dumps(rec, ensure_ascii=False) + "\n")
                                    sf.flush()
                                counts["done"] += 1
                                if counts["done"] % a.progress_every == 0 or counts["done"] == len(todo):
                                    el = time.time() - t0
                                    print("[%d/%d] %.0fs, %.2f tasks/s, request failures %d" % (
                                        counts["done"], len(todo), el, counts["done"] / max(el, 1e-9), counts["request_failed"]),
                                        flush=True)
                except KeyboardInterrupt:
                    print("\ninterrupted: finished tasks are saved; run again to resume", file=sys.stderr)
                    for f in pending:
                        f.cancel()
                    req_pool.shutdown(wait=False, cancel_futures=True)
                    jpool.shutdown(wait=False, cancel_futures=True)
        finally:
            judge.close()
        if counts["request_failed"]:
            print("NOTE: %d task(s) had no answer from the server; run again to retry them" % counts["request_failed"])
    st, rows = build_outputs(tasks_by_id, state_path, a.out, a.cap, a.keep_unclean)
    print_stats(st)
    print("wrote %s (%d rows), %s.stats.json, per-task state %s" % (a.out, len(rows), a.out, state_path))
    return 0


# ---------------------------------------------------------------- self-test (fake server)

def self_test(a):
    import http.server
    import tempfile
    repo = os.path.expanduser(a.repo)
    data = os.path.join(repo, "corpus", "out", "hooah-pilot-nofm.jsonl")
    if not os.path.isfile(data):
        print("SELF-TEST FAILED: %s not found (give --repo)" % data)
        return 1
    tasks, _ = hj.load_tasks(data)
    byid = {t["id"]: t for t in tasks}
    need = ("data-567", "data-473", "data-511")
    if any(i not in byid for i in need):
        print("SELF-TEST FAILED: corpus rows %s missing from %s" % ([i for i in need if i not in byid], data))
        return 1
    rows = {}
    with open(data, encoding="utf-8") as f:
        for line in f:
            r = json.loads(line)
            if r["id"] in need:
                rows[r["id"]] = r
    good = rows["data-567"]["messages"][2]["content"]
    # data-473 shows only `square_of_sum(0) == 0`: a constant 0 passes the shown test and fails the hidden ones
    shown_only = "```hua\nfn square_of_sum(n Int) Int\n    0\n```"
    junk = "I am not able to write that in Hooah."
    plan = {  # task id -> the k replies the fake server returns (k = 4)
        "data-567": [good, good, good.replace("\n```", "\n\n```"), "```hua\nfn damage_after_armor(raw Int, defense Int) Int\n    raw - defense\n```"],
        "data-473": [shown_only, shown_only, junk, shown_only],
        "data-511": [junk, "```hua\nfn count_one_bits(num Int) Int\n    wrong(\n```", junk, junk],
    }
    by_user = {byid[i]["user"]: i for i in need}
    seen_bodies = []

    class H(http.server.BaseHTTPRequestHandler):
        def do_POST(self):
            body = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
            seen_bodies.append(body)
            tid = by_user[body["messages"][1]["content"]]
            reps = plan[tid][:body["n"]]
            out = json.dumps({"choices": [{"index": i, "message": {"role": "assistant", "content": t}, "finish_reason": "stop"}
                                          for i, t in enumerate(reps)]}).encode()
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(out)))
            self.end_headers()
            self.wfile.write(out)

        def log_message(self, *x):
            pass

    srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), H)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    problems = []
    with tempfile.TemporaryDirectory() as tmp:
        inp = os.path.join(tmp, "in.jsonl")
        with open(inp, "w", encoding="utf-8") as f:
            for i in need:  # plus one fix-pair row and one multi-turn row, which must be skipped
                f.write(json.dumps(rows[i]) + "\n")
            f.write(json.dumps({"id": "data-567+fix", "messages": rows["data-567"]["messages"], "fn": "x", "shown": [], "hidden": []}) + "\n")
        indep_dir = os.path.join(tmp, "indep")
        os.makedirs(indep_dir)
        with open(os.path.join(indep_dir, "x.tsv"), "w", encoding="utf-8") as f:
            f.write("id\ttest\tstatus\n")
            f.write("data-567\tdamage_after_armor(100, 1) == 99\tok\n")
            f.write("data-567\tdamage_after_armor(100, 1) == 5\trejected\n")  # not ok: must be ignored
        out = os.path.join(tmp, "out.jsonl")
        args = ["--data", inp, "--model", "fake", "--url", "http://127.0.0.1:%d/v1" % srv.server_address[1], "--out", out,
                "--k", "4", "--repo", repo, "--indep-dir", indep_dir, "--concurrency", "4", "--cap", "2"]
        if a.hua:
            args += ["--hua", a.hua]
        a2 = parse_args(args)
        run(a2)
        kept = [json.loads(l) for l in open(out, encoding="utf-8")]
        ids = [r["id"] for r in kept]
        if ids != ["data-567+rft1"]:
            problems.append("kept ids %s, wanted ['data-567+rft1'] (3 identical-after-normalisation passes -> 1 row; "
                            "the shown-only reply must fail hidden; junk must fail)" % ids)
        else:
            r = kept[0]
            if [m["role"] for m in r["messages"]] != ["system", "user", "assistant"] or r["messages"][2]["content"] != good.rstrip("\n"):
                problems.append("kept row has the wrong message format")
        st = json.load(open(out + ".stats.json"))
        want = {"tasks": 3, "tasks_with_pass": 1, "k": 4, "rows_written": 1}
        for k, v in want.items():
            if st.get(k) != v:
                problems.append("stats %s = %s, wanted %s" % (k, st.get(k), v))
        # data-473: 3 shown-only replies fail on hidden; its record has no pass. data-567: 3 of 4 pass.
        if abs(st.get("pass@1", -1) - (3 / 4 + 0 + 0) / 3) > 1e-6:
            problems.append("pass@1 = %s, wanted 0.25" % st.get("pass@1"))
        if abs(st.get("pass@k", -1) - 1 / 3) > 1e-3:
            problems.append("pass@k = %s, wanted 1/3" % st.get("pass@k"))
        if not all(b.get("n") == 4 and b.get("temperature") == 0.8 and b.get("top_p") == 0.95 for b in seen_bodies):
            problems.append("request parameters are not n=4, temperature 0.8, top_p 0.95")
        # resume: a second run must make no new requests
        before = len(seen_bodies)
        run(parse_args(args))
        if len(seen_bodies) != before:
            problems.append("resume re-requested finished tasks (%d new requests)" % (len(seen_bodies) - before))
        # an independent test that is wrong for the good reply must make it fail: use an ok line that is false
        with open(os.path.join(indep_dir, "y.tsv"), "w", encoding="utf-8") as f:
            f.write("data-567\tdamage_after_armor(100, 1) == 5\tok\n")
        out2 = os.path.join(tmp, "out2.jsonl")
        a3 = parse_args(args[:args.index("--out")] + ["--out", out2] + args[args.index("--out") + 2:])
        run(a3)
        if open(out2, encoding="utf-8").read().strip():
            problems.append("a false independent ok test did not make the reply fail")
    srv.shutdown()
    print("SELF-TEST " + ("FAILED: " + "; ".join(problems) if problems else "OK"))
    return 1 if problems else 0


# ---------------------------------------------------------------- arguments

def parse_args(argv=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--data", help="input JSONL from assemble.py (fn-style, single-turn rows are used)")
    p.add_argument("--out", help="output JSONL of new training rows (also OUT.tasks.jsonl, OUT.stats.json)")
    p.add_argument("--model", help="model name on the server (vLLM --served-model-name or LoRA module name)")
    p.add_argument("--url", default="http://127.0.0.1:8000/v1", help="OpenAI-compatible base URL (default %(default)s)")
    p.add_argument("--repo", default=hj.default_repo(), help="repo checkout with corpus/ and target/release/hua (default ~/hua)")
    p.add_argument("--hua", help="hua binary (default REPO/target/release/hua)")
    p.add_argument("--indep-dir", help="folder of independent test TSVs (default REPO/corpus/indep; missing = none)")
    p.add_argument("--no-indep", action="store_true", help="ignore the independent tests")
    p.add_argument("--k", type=int, default=8, help="samples per task (default %(default)s)")
    p.add_argument("--temperature", type=float, default=0.8)
    p.add_argument("--top-p", type=float, default=0.95)
    p.add_argument("--max-tokens", type=int, default=3072, help="per reply; a reply cut off here is not judged (default %(default)s)")
    p.add_argument("--cap", type=int, default=2, help="most kept replies per task (default %(default)s)")
    p.add_argument("--keep-unclean", action="store_true",
                   help="also keep replies whose own >> lines fail (default: drop them, they would teach a false test)")
    p.add_argument("--concurrency", type=int, default=16, help="requests in flight (default %(default)s)")
    p.add_argument("--judge-workers", type=int, default=max(2, min(32, (os.cpu_count() or 4))), help="parallel judge threads (default: CPU count, max 32)")
    p.add_argument("--judge-time-limit", type=float, default=60.0, help="seconds per reply for all hua runs (default %(default)s)")
    p.add_argument("--timeout", type=float, default=900.0, help="seconds per request (default %(default)s)")
    p.add_argument("--retries", type=int, default=3, help="tries per request (default %(default)s)")
    p.add_argument("--seed", type=int, help="sampling seed sent to the server (default: none, so runs differ)")
    p.add_argument("--extra-json", help='JSON object merged into the request body, e.g. \'{"top_k": 20}\'')
    p.add_argument("--limit", type=int, help="process at most N new tasks this run (smoke test)")
    p.add_argument("--limit-total", action="store_true", help="make --limit count tasks already finished too")
    p.add_argument("--progress-every", type=int, default=10)
    p.add_argument("--self-test", action="store_true", help="run against a fake local server; no GPU, no network")
    a = p.parse_args(argv)
    a.extra = None
    if a.extra_json:
        try:
            a.extra = json.loads(a.extra_json)
            assert isinstance(a.extra, dict)
        except Exception:
            p.error("--extra-json must be a JSON object")
    if a.self_test:
        return a
    for name in ("data", "out", "model"):
        if not getattr(a, name):
            p.error("--%s is required" % name)
    if not os.path.isfile(a.data):
        p.error("data file not found: %s" % a.data)
    if a.k < 1 or a.cap < 1 or a.concurrency < 1 or a.judge_workers < 1:
        p.error("--k, --cap, --concurrency and --judge-workers must be at least 1")
    a.data, a.out = os.path.expanduser(a.data), os.path.expanduser(a.out)
    return a


def main():
    a = parse_args()
    if a.self_test:
        sys.exit(self_test(a))
    sys.exit(run(a))


if __name__ == "__main__":
    main()
