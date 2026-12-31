#!/usr/bin/env python3
"""
Cold-write LLM evaluation & token-efficiency grader for Hooah vs Python.

Usage:
  python grade.py --prompt t01_csv_totals         # print cold-write prompt with `hua fm --brief`
  python grade.py --dir solutions_hua --lang hua  # grade a folder of <task_id>.hua solutions
  python grade.py --dir solutions_py  --lang py   # grade a folder of <task_id>.py solutions
"""
import argparse
import json
import os
import re
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
HUA = os.path.join(REPO, "hua.cmd" if os.name == "nt" else "hua.sh")
HUA_BIN = os.path.join(REPO, "bin", "hua.exe" if os.name == "nt" else "hua")


def count_tokens(text: str) -> int:
    try:
        import tiktoken  # type: ignore
        enc = tiktoken.get_encoding("cl100k_base")
        return len(enc.encode(text))
    except Exception:
        # Calibrated fallback: identifiers/numbers + punctuation chunks (~cl100k_base within ~5%)
        return len(re.findall(r"[A-Za-z_][A-Za-z0-9_]*|[0-9]+|[^\sA-Za-z0-9_]", text))


def load_tasks():
    with open(os.path.join(HERE, "tasks.json"), "r", encoding="utf-8") as f:
        return json.load(f)["tasks"]


def print_prompt(task_id: str):
    tasks = {t["id"]: t for t in load_tasks()}
    if task_id not in tasks:
        print(f"Unknown task: {task_id}. Available: {', '.join(tasks)}", file=sys.stderr)
        sys.exit(2)
    brief = subprocess.run([HUA_BIN, "fm", "--brief"], capture_output=True, text=True, check=True).stdout
    t = tasks[task_id]
    print("=== HOOAH MANUAL BRIEF ===")
    print(brief.strip())
    print("\n=== TASK ===")
    print(f"{t['id']}: {t['title']}")
    print(t["prompt"])
    print("\nOutput only a complete, self-contained .hua program with `rule main(sys)`.")


def run_hua_task(src_path: str, cases: list):
    exe_path = src_path + (".exe" if os.name == "nt" else ".bin")
    cmd = [HUA, "build", src_path, "-o", exe_path] if os.name == "nt" else ["sh", HUA, "build", src_path, "-o", exe_path]
    t0 = time.perf_counter()
    b = subprocess.run(cmd, capture_output=True, text=True)
    build_ms = (time.perf_counter() - t0) * 1000
    if b.returncode != 0:
        return False, f"compile failed: {(b.stderr or b.stdout).strip()[:200]}", build_ms, 0.0
    run_ms = 0.0
    try:
        for idx, c in enumerate(cases):
            t1 = time.perf_counter()
            r = subprocess.run([exe_path], input=c["stdin"], capture_output=True, text=True, timeout=10)
            run_ms += (time.perf_counter() - t1) * 1000
            got = r.stdout.replace("\r\n", "\n")
            if r.returncode != 0 or got != c["stdout"]:
                return False, f"case {idx}: rc={r.returncode} got={got!r} expected={c['stdout']!r}", build_ms, run_ms
    finally:
        if os.path.exists(exe_path):
            try:
                os.remove(exe_path)
            except OSError:
                pass
    return True, "ok", build_ms, run_ms


def run_py_task(src_path: str, cases: list):
    run_ms = 0.0
    for idx, c in enumerate(cases):
        t1 = time.perf_counter()
        r = subprocess.run([sys.executable, src_path], input=c["stdin"], capture_output=True, text=True, timeout=10)
        run_ms += (time.perf_counter() - t1) * 1000
        got = r.stdout.replace("\r\n", "\n")
        if r.returncode != 0 or got != c["stdout"]:
            return False, f"case {idx}: rc={r.returncode} got={got!r} expected={c['stdout']!r}", 0.0, run_ms
    return True, "ok", 0.0, run_ms


def grade_dir(sol_dir: str, lang: str):
    ext = ".hua" if lang == "hua" else ".py"
    tasks = load_tasks()
    passed = 0
    total_tokens = 0
    total_bytes = 0
    print(f"{'task':<22} {'status':<6} {'tokens':>7} {'bytes':>7} {'build_ms':>9} {'run_ms':>8}  note")
    for t in tasks:
        p = os.path.join(sol_dir, t["id"] + ext)
        if not os.path.isfile(p):
            print(f"{t['id']:<22} {'MISS':<6} {0:>7} {0:>7} {0:>9.1f} {0:>8.1f}  missing {t['id']}{ext}")
            continue
        with open(p, "r", encoding="utf-8") as f:
            src = f.read()
        toks = count_tokens(src)
        nbytes = len(src.encode("utf-8"))
        total_tokens += toks
        total_bytes += nbytes
        ok, note, bms, rms = run_hua_task(p, t["cases"]) if lang == "hua" else run_py_task(p, t["cases"])
        if ok:
            passed += 1
        print(f"{t['id']:<22} {'PASS' if ok else 'FAIL':<6} {toks:>7} {nbytes:>7} {bms:>9.1f} {rms:>8.1f}  {note}")
    print(f"\nSummary ({lang}): {passed}/{len(tasks)} passed | total_tokens={total_tokens} | total_bytes={total_bytes}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--prompt", help="Print cold-write prompt for a task id")
    ap.add_argument("--dir", help="Directory containing <task_id>.hua or <task_id>.py")
    ap.add_argument("--lang", choices=["hua", "py"], default="hua")
    args = ap.parse_args()
    if args.prompt:
        print_prompt(args.prompt)
    elif args.dir:
        grade_dir(args.dir, args.lang)
    else:
        ap.print_help()
        sys.exit(2)


if __name__ == "__main__":
    main()
