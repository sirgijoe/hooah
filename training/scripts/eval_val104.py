import argparse
import concurrent.futures
import json
import os
import re
import subprocess
import sys
import time
import urllib.request

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
REPO_ROOT = os.path.dirname(os.path.dirname(SCRIPT_DIR))
sys.path.insert(0, SCRIPT_DIR)
import train as train_mod

DATA_PATH = os.path.join(REPO_ROOT, "training", "data", "hooah_val_2.jsonl")
WORK_DIR = os.path.join(REPO_ROOT, "build", "eval")
HUA_EXE = os.path.join(REPO_ROOT, "bin", "hua.exe")
RT_DIR = os.path.join(REPO_ROOT, "compiler", "runtime")
OLLAMA_URL = "http://127.0.0.1:11434/api/chat"


def extract_hua(reply: str) -> str:
    m = re.search(r"```(?:hua|hooah)?\s*\n(.*?)```", reply, re.DOTALL)
    if m:
        return m.group(1).strip() + "\n"
    stripped = re.sub(r"^```(?:hua|hooah)?\s*\n", "", reply.strip())
    stripped = re.sub(r"\n?```\s*$", "", stripped)
    return stripped.strip() + "\n"


def extract_required_rules(user_prompt: str) -> set:
    return set(re.findall(r"^rule\s+([A-Za-z_][A-Za-z0-9_]*)\s*\(", user_prompt, re.M))


def extract_oracle_tests(ref_code: str, allowed_rules: set):
    """Extract reference >> tests ONLY for public required rules (skip _helpers & off-contract tests)."""
    lines = ref_code.splitlines()
    pending = []
    short_groups = []  # list of (rule_name, [>> lines])
    standalone = []
    for ln in lines:
        s = ln.strip()
        if s.startswith(">>"):
            pending.append(s)
        elif s.startswith("rule ") and pending:
            m = re.match(r"rule\s+([A-Za-z_][A-Za-z0-9_]*)\s*\(", s)
            rname = m.group(1) if m else ""
            is_public = (not rname.startswith("_")) and (not allowed_rules or rname in allowed_rules)
            if is_public:
                short_this = []
                for t in pending:
                    if re.match(r"^>>\s*\(", t) and rname:
                        short_this.append(t)
                    elif not re.search(r"\b_[A-Za-z0-9_]*\s*\(", t):
                        standalone.append(t)
                if short_this:
                    short_groups.append((rname, short_this))
            pending = []
        elif s and not s.startswith("//"):
            if pending:
                for t in pending:
                    if not re.search(r"\b_[A-Za-z0-9_]*\s*\(", t):
                        standalone.append(t)
                pending = []
    if pending:
        for t in pending:
            if not re.search(r"\b_[A-Za-z0-9_]*\s*\(", t):
                standalone.append(t)
    # Also filter standalone tests so they don't invoke unrequired top-level helper rules
    if allowed_rules and "main" not in allowed_rules:
        filtered_stand = []
        for t in standalone:
            m_call = re.match(r"^>>\s*([A-Za-z_][A-Za-z0-9_]*)\s*\(", t)
            if m_call and m_call.group(1) not in allowed_rules:
                continue
            filtered_stand.append(t)
        standalone = filtered_stand
    return short_groups, standalone


def splice_oracle_tests(model_code: str, short_groups, standalone) -> str:
    """Strip model >> lines and splice reference oracle >> lines onto matching rules."""
    stripped_lines = [ln for ln in model_code.splitlines() if not ln.strip().startswith(">>")]
    if not short_groups and not standalone:
        return "\n".join(stripped_lines) + "\n"

    # Insert short_groups right above the matching `rule <name>(` in model_code
    used_groups = set()
    out = []
    for ln in stripped_lines:
        s = ln.strip()
        m = re.match(r"rule\s+([A-Za-z_][A-Za-z0-9_]*)\s*\(", s)
        if m:
            rname = m.group(1)
            for idx, (target_name, tlines) in enumerate(short_groups):
                if idx not in used_groups and target_name == rname:
                    out.extend(tlines)
                    used_groups.add(idx)
        out.append(ln)

    # Any unmatched short_groups get converted or appended if rule missing (will fail honestly)
    for idx, (target_name, tlines) in enumerate(short_groups):
        if idx not in used_groups:
            for t in tlines:
                # Convert >> (args) == val -> >> target_name(args) == val
                out.append(re.sub(r"^>>\s*\(", f">> {target_name}(", t, count=1))
    out.extend(standalone)
    return "\n".join(out) + "\n"


def query_ollama(model_name: str, messages: list, temperature: float = 0.0, seed: int = 0) -> tuple[str, float]:
    opts = {"temperature": temperature, "repeat_penalty": 1.1, "num_ctx": 4096, "num_predict": 2048}
    if seed:
        opts["seed"] = seed
    payload = {
        "model": model_name,
        "messages": messages,
        "think": False,
        "stream": False,
        "options": opts,
    }
    req = urllib.request.Request(
        OLLAMA_URL,
        data=json.dumps(payload).encode("utf-8"),
        headers={"Content-Type": "application/json"},
    )
    t0 = time.time()
    with urllib.request.urlopen(req, timeout=180) as resp:
        data = json.loads(resp.read().decode("utf-8"))
    dt = time.time() - t0
    return data["message"]["content"], dt


def compile_and_test_hua(stem: str, hua_src: str, require_tests: bool, run_cwd=None) -> tuple[str, str]:
    """run_cwd: folder the compiled test program runs in (default: the current folder, as before)."""
    hua_path = os.path.join(WORK_DIR, "hua", stem + ".hua")
    c_path = os.path.join(WORK_DIR, "c", stem + ".c")
    obj_path = os.path.join(WORK_DIR, "obj", stem + ".obj")
    exe_path = os.path.join(WORK_DIR, "bin", stem + ".exe")
    rt_obj = os.path.join(WORK_DIR, "hua_rt.obj")
    with open(hua_path, "w", encoding="utf-8", newline="\n") as f:
        f.write(hua_src)

    r1 = subprocess.run([HUA_EXE, "test", hua_path, c_path], capture_output=True, text=True)
    if r1.returncode != 0 or not os.path.exists(c_path):
        msg = (r1.stderr + "\n" + r1.stdout).strip().splitlines()
        return "HUA_FAIL", msg[0] if msg else f"exit_{r1.returncode}"

    r2 = subprocess.run(
        ["cl", "/nologo", "/W0", "/O1", "/std:c11", f"/I{RT_DIR}", c_path, rt_obj, f"/Fo:{obj_path}", f"/Fe:{exe_path}", "/link", "/STACK:16777216"],
        capture_output=True,
        text=True,
    )
    if r2.returncode != 0:
        msg = [l for l in (r2.stdout + "\n" + r2.stderr).splitlines() if "error " in l]
        return "CL_FAIL", msg[0] if msg else "cl_error"

    try:
        r3 = subprocess.run([exe_path], capture_output=True, text=True, timeout=5, cwd=run_cwd,
                            stdin=subprocess.DEVNULL if run_cwd else None)
    except subprocess.TimeoutExpired:
        return "TIMEOUT", "timeout"
    for p in (exe_path, obj_path):
        try:
            os.remove(p)
        except OSError:
            pass
    if r3.returncode != 0:
        bad = [l.strip() for l in (r3.stdout + "\n" + r3.stderr).splitlines() if "FAIL" in l or "fault" in l]
        return "TEST_FAIL", bad[0] if bad else f"exit_{r3.returncode}"
    passes = sum(1 for l in r3.stdout.splitlines() if l.startswith("PASS "))
    if require_tests and passes == 0:
        return "NO_TESTS", "0 assertions executed"
    return "PASS", f"{passes} passed"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--model", default="hooah-qwen3.5:4b-1")
    ap.add_argument("--val-file", default="")
    ap.add_argument("--limit", type=int, default=0)
    ap.add_argument("--repair", type=int, default=1)
    ap.add_argument("--best-of", type=int, default=1)
    ap.add_argument("--temp", type=float, default=0.6)
    ap.add_argument("--out", default="")
    args = ap.parse_args()
    if not args.out:
        import re as _re
        _safe_model = _re.sub(r"[^A-Za-z0-9._-]+", "_", args.model).strip("_") or "model"
        _mode = f"bo{args.best_of}" if args.best_of > 1 else "1shot"
        args.out = f"results_{_safe_model}_{_mode}.json"

    for sub in ("hua", "c", "obj", "bin"):
        os.makedirs(os.path.join(WORK_DIR, sub), exist_ok=True)

    rt_obj = os.path.join(WORK_DIR, "hua_rt.obj")
    rt_comp = subprocess.run(
        ["cl", "/nologo", "/W0", "/O2", "/std:c11", "/c", os.path.join(RT_DIR, "hua_rt.c"), f"/Fo:{rt_obj}"],
        capture_output=True,
        text=True,
    )
    if rt_comp.returncode != 0:
        print("Failed to compile hua_rt.obj", rt_comp.stdout, rt_comp.stderr)
        sys.exit(1)

    if args.val_file:
        val_rows = [(idx, json.loads(ln)) for idx, ln in enumerate(open(args.val_file, encoding="utf-8")) if ln.strip()]
    else:
        rows = train_mod.load_rows(DATA_PATH)
        _, val_rows = train_mod.split_rows(rows, val_frac=0.05, val_seed=23)
    if args.limit > 0:
        val_rows = val_rows[: args.limit]
    print(f"Evaluating {len(val_rows)} held-out validation tasks with {args.model} (best_of={args.best_of}, temp={args.temp}, repair={args.repair})...", flush=True)

    stats = {"total": len(val_rows), "c_ok": 0, "self_pass": 0, "oracle_applicable": 0, "oracle_pass": 0, "oracle_pass_s1": 0, "c_ok_s1": 0, "leaks_s2": 0, "repaired_wins": 0}
    results = []
    s2_pat = re.compile(r"\b(?:fn|record|enum)\s|\b(?:Ok|Err|Some)\(|\bfor\s+\w+\s+in\b")

    for i, (_, row) in enumerate(val_rows, 1):
        rid = row["id"]
        msgs = row["messages"][:-1]  # system + user only
        req_rules = extract_required_rules(msgs[-1]["content"])
        ref_code = extract_hua(row["messages"][-1]["content"])

        best_reply, best_code, self_status_s1, self_detail_s1, dt = "", "", "HUA_FAIL", "", 0.0
        for k in range(max(1, args.best_of)):
            cur_temp = 0.0 if k == 0 else args.temp
            rep_k, dt_k = query_ollama(args.model, msgs, temperature=cur_temp, seed=(100 + k if k > 0 else 0))
            dt += dt_k
            code_k = extract_hua(rep_k)
            st_k, det_k = compile_and_test_hua(f"{i:03d}_s{k}", code_k, require_tests=False)
            if k == 0:
                reply, model_code, s1_st, s1_det = st_k, det_k, st_k, det_k
                best_reply, best_code, self_status_s1, self_detail_s1 = rep_k, code_k, st_k, det_k
            else:
                rank = {"PASS": 3, "TEST_FAIL": 2, "NO_TESTS": 1, "TIMEOUT": 1, "CL_FAIL": 0, "HUA_FAIL": 0}
                if rank.get(st_k, 0) > rank.get(self_status_s1, 0):
                    best_reply, best_code, self_status_s1, self_detail_s1 = rep_k, code_k, st_k, det_k
            if st_k == "PASS":
                break

        model_code = best_code
        reply = best_reply
        c_ok_s1 = self_status_s1 not in ("HUA_FAIL",)
        if c_ok_s1:
            stats["c_ok_s1"] += 1

        short_g, stand_g = extract_oracle_tests(ref_code, req_rules)
        oracle_status_s1, oracle_detail_s1 = "NA", "no public oracle >> tests"
        if short_g or stand_g:
            spliced_s1 = splice_oracle_tests(model_code, short_g, stand_g)
            oracle_status_s1, oracle_detail_s1 = compile_and_test_hua(f"{i:03d}_oracle", spliced_s1, require_tests=True)
            if oracle_status_s1 == "PASS":
                stats["oracle_pass_s1"] += 1

        self_status, self_detail = self_status_s1, self_detail_s1
        oracle_status, oracle_detail = oracle_status_s1, oracle_detail_s1
        if args.repair > 0 and self_status_s1 != "PASS":
            rep_detail = self_detail_s1
            if self_status_s1 == "TEST_FAIL":
                m_ln = re.search(r"line\s+(\d+)", self_detail_s1)
                if m_ln:
                    ln_no = int(m_ln.group(1))
                    src_lines = model_code.splitlines()
                    if 1 <= ln_no <= len(src_lines) and src_lines[ln_no - 1].strip().startswith(">>"):
                        rep_detail = f"{self_detail_s1} ({src_lines[ln_no - 1].strip()})"
            repair_prompt = (
                f"Your Hooah code failed self-check ({self_status_s1}):\n{rep_detail}\n\n"
                "Fix the code carefully (check loop bounds, edge cases, exact field/rule names, and valid Hooah syntax) "
                "and reply with the full corrected file in one ```hua fenced block and nothing else."
            )
            rep_msgs = msgs + [{"role": "assistant", "content": reply}, {"role": "user", "content": repair_prompt}]
            rep_reply, dt2 = query_ollama(args.model, rep_msgs, temperature=0.0)
            dt += dt2
            rep_code = extract_hua(rep_reply)
            r_self_status, r_self_detail = compile_and_test_hua(f"{i:03d}_rep_self", rep_code, require_tests=False)
            if r_self_status == "PASS" or (self_status_s1 == "HUA_FAIL" and r_self_status != "HUA_FAIL"):
                model_code = rep_code
                self_status, self_detail = r_self_status, r_self_detail
                if short_g or stand_g:
                    spliced_rep = splice_oracle_tests(model_code, short_g, stand_g)
                    oracle_status, oracle_detail = compile_and_test_hua(f"{i:03d}_rep_oracle", spliced_rep, require_tests=True)
                    if oracle_status == "PASS" and oracle_status_s1 != "PASS":
                        stats["repaired_wins"] += 1

        a_nostr = re.sub(r'"(?:\\.|[^"\\])*"', "", model_code)
        has_s2 = bool(s2_pat.search(a_nostr))
        if has_s2:
            stats["leaks_s2"] += 1

        if self_status not in ("HUA_FAIL",):
            stats["c_ok"] += 1
        if self_status == "PASS":
            stats["self_pass"] += 1
        if short_g or stand_g:
            stats["oracle_applicable"] += 1
            if oracle_status == "PASS":
                stats["oracle_pass"] += 1

        results.append({
            "id": rid,
            "dt": round(dt, 2),
            "s2_leak": has_s2,
            "s1_self_status": self_status_s1,
            "s1_oracle_status": oracle_status_s1,
            "self_status": self_status,
            "self_detail": self_detail,
            "oracle_status": oracle_status,
            "oracle_detail": oracle_detail,
        })
        if i <= 3 or i % 10 == 0 or i == len(val_rows):
            print(f"  [{i:3d}/{len(val_rows)}] {rid:35s} s1={oracle_status_s1:9s} fin={oracle_status:9s} ({dt:.1f}s) | s1_ok={stats['oracle_pass_s1']} fin_ok={stats['oracle_pass']}/{stats['oracle_applicable']}", flush=True)

    with open(os.path.join(WORK_DIR, args.out), "w", encoding="utf-8") as f:
        json.dump({"stats": stats, "results": results}, f, indent=2)

    t = stats["total"]
    oa = max(1, stats["oracle_applicable"])
    print("\n=== VALIDATION BENCHMARK COMPLETE ===")
    print(f"Tasks:            {t}")
    print(f"S1 Syntax/Type:   {stats['c_ok_s1']}/{t} ({100.0 * stats['c_ok_s1'] / t:.1f}%)")
    print(f"Final Syntax/Type:{stats['c_ok']}/{t} ({100.0 * stats['c_ok'] / t:.1f}%)")
    print(f"Self-Test PASS:   {stats['self_pass']}/{t} ({100.0 * stats['self_pass'] / t:.1f}%)")
    print(f"S1 Oracle PASS:   {stats['oracle_pass_s1']}/{oa} ({100.0 * stats['oracle_pass_s1'] / oa:.1f}%)")
    print(f"Final Oracle PASS:{stats['oracle_pass']}/{oa} ({100.0 * stats['oracle_pass'] / oa:.1f}%)  (+{stats['repaired_wins']} repair wins)")
    print(f"Surface-2 Leaks:  {stats['leaks_s2']}/{t}")


if __name__ == "__main__":
    main()
