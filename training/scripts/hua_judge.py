#!/usr/bin/env python3
"""Shared judge helpers for rft.py and grpo.py (standard library only; no GPU, no network).

Wraps the eval-like judge of corpus/tools/harvest.py (judge_eval) so it can be used from many
threads, with a wall-clock limit per reply, a cache by code hash and the independent tests of
corpus/indep/*.tsv. harvest.py itself is imported from the repo checkout and never changed.

    python training/hua_judge.py --self-test [--repo ~/hua]
"""
import glob
import hashlib
import importlib.util
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time

_tl = threading.local()
_harvest = None


def die(msg):
    print("\nERROR: " + msg, file=sys.stderr)
    sys.exit(1)


def default_repo():
    return os.path.expanduser("~/hua")


def load_harvest(repo):
    """Import corpus/tools/harvest.py of the repo checkout (once) and install the deadline hook."""
    global _harvest
    if _harvest is not None:
        return _harvest
    path = os.path.join(os.path.expanduser(repo), "corpus", "tools", "harvest.py")
    if not os.path.isfile(path):
        die("harvest.py not found at %s (give the repo checkout with --repo)" % path)
    spec = importlib.util.spec_from_file_location("hua_harvest", path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    orig = mod.run

    def run(hua, args, cwd, timeout):
        # harvest.judge calls the module-level run(); this keeps the whole judging of one reply
        # inside the per-thread deadline (set by Judge.evaluate), whatever harvest's own timeouts are.
        dl = getattr(_tl, "deadline", None)
        if dl is not None:
            rem = dl - time.monotonic()
            if rem <= 0:
                return 124, "timed out"
            timeout = min(timeout, rem)
        return orig(hua, args, cwd, timeout)

    mod.run = run
    _harvest = mod
    return mod


def find_hua(repo, hua=None, build=False):
    """Path of the hua binary; with build=True runs `cargo build --release` when it is missing."""
    path = os.path.expanduser(hua) if hua else os.path.join(os.path.expanduser(repo), "target", "release", "hua")
    if os.path.isfile(path):
        return path
    if build and not hua:
        print("hua binary missing; running cargo build --release in %s" % repo, flush=True)
        r = subprocess.run(["cargo", "build", "--release"], cwd=os.path.expanduser(repo))
        if r.returncode == 0 and os.path.isfile(path):
            return path
    die("hua binary not found at %s. Build it on the instance: cd %s && cargo build --release "
        "(or pass --hua PATH)" % (path, repo))


# ---------------------------------------------------------------- tasks and tests

def load_tasks(path):
    """fn-style single-turn rows of an assemble.py file.

    A task needs messages system+user+assistant, an id without '+', and "fn", "shown", "hidden".
    Returns (tasks, skipped) where skipped counts rows by reason.
    """
    tasks, skipped = [], {}

    def skip(why):
        skipped[why] = skipped.get(why, 0) + 1

    seen = set()
    with open(path, encoding="utf-8") as f:
        for line in f:
            if not line.strip():
                continue
            try:
                r = json.loads(line)
                rid, ms = r["id"], r["messages"]
            except (ValueError, KeyError, TypeError):
                skip("unreadable")
                continue
            roles = [m.get("role") for m in ms] if isinstance(ms, list) else []
            if "+" in rid:
                skip("fix/planted id")
            elif roles != ["system", "user", "assistant"]:
                skip("not single-turn system+user+assistant")
            elif not (isinstance(r.get("fn"), str) and isinstance(r.get("shown"), list) and isinstance(r.get("hidden"), list)):
                skip("not fn-style (no fn/shown/hidden)")
            elif rid in seen:
                skip("duplicate id")
            else:
                seen.add(rid)
                tasks.append({"id": rid, "system": ms[0]["content"], "user": ms[1]["content"], "fn": r["fn"],
                              "shown": [str(x) for x in r["shown"]], "hidden": [str(x) for x in r["hidden"]]})
    return tasks, skipped


def load_indep(indep_dir):
    """corpus/indep/*.tsv: id <TAB> test line <TAB> status. Only status "ok" lines are used.
    Returns ({id: [test line, ...]}, number of lines used, number ignored)."""
    out, used, ignored = {}, 0, 0
    for p in sorted(glob.glob(os.path.join(os.path.expanduser(indep_dir), "*.tsv"))):
        with open(p, encoding="utf-8", errors="replace") as f:
            for line in f:
                c = line.rstrip("\r\n").split("\t")
                if len(c) < 3 or not c[0].strip():
                    continue
                if c[-1].strip().lower() != "ok":
                    ignored += 1
                    continue
                t = "\t".join(c[1:-1]).strip()
                if not t:
                    continue
                lst = out.setdefault(c[0].strip(), [])
                if t not in lst:
                    lst.append(t)
                    used += 1
    return out, used, ignored


def with_indep(task, indep):
    """The task's hidden list extended by its independent ok tests (no duplicates)."""
    hidden = list(task["hidden"])
    have = {h.strip() for h in hidden} | {s.strip() for s in task["shown"]}
    for t in indep.get(task["id"], []):
        if t.strip() not in have:
            hidden.append(t)
            have.add(t.strip())
    return hidden


def normalize_code(code):
    """Key for 'the same program': the model's own >> lines dropped (the judge ignores them),
    trailing blanks removed, blank lines removed."""
    keep = []
    for l in code.replace("\r\n", "\n").split("\n"):
        if l.startswith(">>"):
            continue
        l = l.rstrip()
        if l.strip():
            keep.append(l)
    return "\n".join(keep)


def has_fence(reply, harvest):
    text = harvest.strip_reasoning(reply)
    return any(l.lstrip(" ").startswith("```") for l in text.splitlines())


# ---------------------------------------------------------------- the judge

class Judge:
    """Thread-safe judge. evaluate() never raises; returns a dict:
    passed (shown+hidden(+indep) pass, like the eval), clean (also the reply's own >> lines pass,
    only computed when own_tests=True), kind, diag, message, code."""

    def __init__(self, repo, hua=None, time_limit=None, build=False, cache_max=200000):
        self.h = load_harvest(repo)
        self.hua = find_hua(repo, hua, build)
        self.time_limit = time_limit
        self.base = tempfile.mkdtemp(prefix="hua-judge-")
        self.cache = {}
        self.cache_max = cache_max
        self.lock = threading.Lock()
        self.hits = 0
        self.misses = 0

    def close(self):
        shutil.rmtree(self.base, ignore_errors=True)

    def key(self, task_id, code, own_tests, require_fence):
        raw = "\0".join([task_id, str(own_tests), str(require_fence), code]).encode("utf-8", "replace")
        return hashlib.sha256(raw).hexdigest()

    def evaluate(self, task_id, fn, shown, hidden, reply, own_tests=False, require_fence=False, truncated=False):
        h = self.h
        code = h.extract_code(reply)
        res = {"passed": False, "clean": False, "kind": None, "diag": None, "message": "", "code": code}
        if truncated:
            res["kind"], res["message"] = "too_long", "reply cut off at the token limit; not judged"
            return res
        if require_fence and not has_fence(reply, h):
            res["kind"], res["message"] = "no_fence", "the reply has no fenced code block"
            return res
        if not code.strip():
            res["kind"], res["message"] = "no_code", "the reply holds no code"
            return res
        k = self.key(task_id, code, own_tests, require_fence)
        with self.lock:
            hit = self.cache.get(k)
            if hit is not None:
                self.hits += 1
                return dict(hit)
            self.misses += 1
        work = tempfile.mkdtemp(dir=self.base)
        _tl.deadline = (time.monotonic() + self.time_limit) if self.time_limit else None
        try:
            try:
                kind, msg, diag, _skipped = h.judge_eval(self.hua, code, work, "s", fn, shown, hidden)
                res.update(kind=kind, message=msg, diag=diag, passed=kind is None)
                if kind is None and own_tests:
                    k2, m2, d2 = h.judge(self.hua, code, work, "own", rule=False, warnings_ok=True)
                    res["clean"] = k2 is None
                    if k2:
                        res["message"] = "own tests fail: " + m2[:200]
                if kind is not None and res["message"].startswith("timed out"):
                    res["kind"] = "timeout"
            except Exception as e:  # a judge crash is a failure, never a crash of the run
                res.update(kind="judge_error", message="%s: %s" % (type(e).__name__, e), passed=False)
        finally:
            _tl.deadline = None
            shutil.rmtree(work, ignore_errors=True)
        with self.lock:
            if len(self.cache) >= self.cache_max:
                self.cache.clear()
            self.cache[k] = dict(res)
        return res


# ---------------------------------------------------------------- self-test of this module

def self_test(repo):
    import argparse  # noqa: F401
    judge = Judge(repo, time_limit=10, build=True)
    problems = []
    try:
        tests = ["f(1) == 2", "f(2) == 3"]
        good = "```hua\nfn f(n Int) Int\n    n + 1\n```"
        bad = "```hua\nfn f(n Int) Int\n    n + 2\n```"
        loop = "```hua\nfn f(n Int) Int\n    while true\n        n = n\n    n\n```"
        for name, reply, want in (("good", good, True), ("bad", bad, False), ("junk", "I cannot do that.", False),
                                  ("empty", "", False), ("loop", loop, False)):
            t0 = time.time()
            r = judge.evaluate("t", "f", tests[:1], tests[1:], reply, require_fence=True)
            print("  %-5s passed=%s kind=%s (%.1fs)" % (name, r["passed"], r["kind"], time.time() - t0))
            if r["passed"] != want:
                problems.append("%s: passed=%s, wanted %s (%s)" % (name, r["passed"], want, r["message"][:120]))
        if judge.evaluate("t", "f", tests[:1], tests[1:], good, require_fence=True)["passed"] is not True or judge.hits < 1:
            problems.append("cache did not hit on a repeated reply")
        if "```" in normalize_code(good):
            pass
        a = normalize_code(">> (1) == 2\nfn f(n Int) Int  \n\n    n + 1\n")
        b = normalize_code("fn f(n Int) Int\n    n + 1")
        if a != b:
            problems.append("normalize_code differs: %r vs %r" % (a, b))
    finally:
        judge.close()
    print("hua_judge self-test " + ("FAILED: " + "; ".join(problems) if problems else "OK"))
    return 1 if problems else 0


if __name__ == "__main__":
    import argparse
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--self-test", action="store_true")
    ap.add_argument("--repo", default=default_repo())
    a = ap.parse_args()
    if a.self_test:
        sys.exit(self_test(a.repo))
    ap.print_help()
