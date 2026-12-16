#!/usr/bin/env python3
"""Live Python-vs-Hooah Agent Token A/B Benchmark.

Supports $0 local Ollama (`--provider ollama --model <name>`), Anthropic, OpenAI,
Gemini, or `--dry-run` (prints exact prompt/context budgets with 0 LLM calls).

Measures real LLM-reported input/cached/output tokens, repair rounds, wall time,
and external hidden-oracle pass rate across 3 apples-to-apples tasks:
  1. small_edit      — 1-function change in a ~40-line file
  2. large_file_edit — 1-function change inside a realistic ~40 KB module
  3. refactor_batch  — add a field + error check across a 2-file app
"""

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
import urllib.request

REPO_ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
IS_WIN = os.name == "nt"
HUA_BIN = os.path.join(REPO_ROOT, "bin", "hua.exe" if IS_WIN else "hua")
HUA_PS1 = os.path.join(REPO_ROOT, "hua.ps1")
HUA_SH = os.path.join(REPO_ROOT, "hua.sh")


def _driver_cmd(args):
    if IS_WIN:
        return ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", HUA_PS1] + args
    return ["sh", HUA_SH] + args


def run_hua_bin(args):
    cmd = [HUA_BIN] + args if os.path.isfile(HUA_BIN) else _driver_cmd(args)
    p = subprocess.run(cmd, cwd=REPO_ROOT, capture_output=True, text=True, encoding="utf-8", errors="replace")
    return p.returncode, ((p.stdout or "") + ("\n" + p.stderr if p.stderr else "")).strip()


def run_hua_driver(args):
    p = subprocess.run(_driver_cmd(args), cwd=REPO_ROOT, capture_output=True, text=True, encoding="utf-8", errors="replace")
    return p.returncode, ((p.stdout or "") + ("\n" + p.stderr if p.stderr else "")).strip()


def call_llm(provider, model, system_prompt, user_prompt, no_think=False):
    """Returns (text, usage_dict)."""
    if provider == "ollama":
        host = os.environ.get("OLLAMA_HOST", "http://127.0.0.1:11434").rstrip("/")
        payload = {
            "model": model,
            "stream": False,
            "options": {"temperature": 0.2, "num_ctx": 16384},
            "messages": [
                {"role": "system", "content": system_prompt},
                {"role": "user", "content": user_prompt},
            ],
        }
        if no_think:
            payload["think"] = False
        req = urllib.request.Request(
            f"{host}/api/chat",
            data=json.dumps(payload).encode("utf-8"),
            headers={"content-type": "application/json"},
        )
        with urllib.request.urlopen(req, timeout=180) as resp:
            data = json.loads(resp.read().decode("utf-8"))
        return data["message"]["content"], {
            "input_tokens": data.get("prompt_eval_count", 0),
            "output_tokens": data.get("eval_count", 0),
            "cached_tokens": 0,
        }
    if provider == "anthropic":
        key = os.environ["ANTHROPIC_API_KEY"]
        req = urllib.request.Request(
            "https://api.anthropic.com/v1/messages",
            data=json.dumps({
                "model": model,
                "max_tokens": 2048,
                "temperature": 0.2,
                "system": [{"type": "text", "text": system_prompt, "cache_control": {"type": "ephemeral"}}],
                "messages": [{"role": "user", "content": user_prompt}],
            }).encode("utf-8"),
            headers={"x-api-key": key, "anthropic-version": "2023-06-01", "content-type": "application/json"},
        )
        with urllib.request.urlopen(req, timeout=90) as resp:
            data = json.loads(resp.read().decode("utf-8"))
        u = data.get("usage", {})
        return data["content"][0]["text"], {
            "input_tokens": u.get("input_tokens", 0) + u.get("cache_read_input_tokens", 0) + u.get("cache_creation_input_tokens", 0),
            "output_tokens": u.get("output_tokens", 0),
            "cached_tokens": u.get("cache_read_input_tokens", 0),
        }
    if provider == "openai":
        key = os.environ["OPENAI_API_KEY"]
        req = urllib.request.Request(
            "https://api.openai.com/v1/chat/completions",
            data=json.dumps({
                "model": model,
                "temperature": 0.2,
                "messages": [{"role": "system", "content": system_prompt}, {"role": "user", "content": user_prompt}],
            }).encode("utf-8"),
            headers={"Authorization": f"Bearer {key}", "content-type": "application/json"},
        )
        with urllib.request.urlopen(req, timeout=90) as resp:
            data = json.loads(resp.read().decode("utf-8"))
        u = data.get("usage", {})
        det = u.get("prompt_tokens_details") or {}
        return data["choices"][0]["message"]["content"], {
            "input_tokens": u.get("prompt_tokens", 0),
            "output_tokens": u.get("completion_tokens", 0),
            "cached_tokens": det.get("cached_tokens", 0),
        }
    if provider == "gemini":
        key = os.environ["GEMINI_API_KEY"]
        url = f"https://generativelanguage.googleapis.com/v1beta/models/{model}:generateContent?key={key}"
        req = urllib.request.Request(
            url,
            data=json.dumps({
                "systemInstruction": {"parts": [{"text": system_prompt}]},
                "contents": [{"role": "user", "parts": [{"text": user_prompt}]}],
                "generationConfig": {"temperature": 0.2},
            }).encode("utf-8"),
            headers={"content-type": "application/json"},
        )
        with urllib.request.urlopen(req, timeout=90) as resp:
            data = json.loads(resp.read().decode("utf-8"))
        u = data.get("usageMetadata", {})
        return data["candidates"][0]["content"]["parts"][0]["text"], {
            "input_tokens": u.get("promptTokenCount", 0),
            "output_tokens": u.get("candidatesTokenCount", 0),
            "cached_tokens": u.get("cachedContentTokenCount", 0),
        }
    raise ValueError(f"Unknown provider: {provider}")


def strip_fences(txt):
    s = txt.strip()
    m = re.search(r"```[a-zA-Z0-9_-]*\n(.*?)```", s, re.S)
    if m:
        return m.group(1).strip()
    return s


def _err_summary(out):
    lines = [l.strip() for l in out.splitlines() if l.strip()]
    bad = [l for l in lines if "FAIL" in l or "error" in l.lower() or "hint:" in l or "fault[" in l]
    if bad:
        return " | ".join(bad[:3])[:260]
    return " | ".join(lines[-2:])[:260]
def _add_usage(tot, u):
    for k in ("input_tokens", "output_tokens", "cached_tokens"):
        tot[k] = tot.get(k, 0) + u.get(k, 0)


# ---- Task fixtures (identical semantics in Python and Hooah) --------------------------------------------------------

def make_small_edit_files(d):
    py_path = os.path.join(d, "small.py")
    hua_path = os.path.join(d, "small.hua")
    with open(py_path, "w", encoding="utf-8") as f:
        f.write(
            'def safe_rate(part: int, total: int) -> int:\n'
            '    return (part * 100) // total\n\n'
            'if __name__ == "__main__":\n'
            '    import sys\n'
            '    a, b = int(sys.argv[1]), int(sys.argv[2])\n'
            '    print(safe_rate(a, b))\n'
        )
    with open(hua_path, "w", encoding="utf-8") as f:
        f.write(
            '// integer percentage 0..100\n'
            '>> safe_rate(25, 100) == 25\n'
            'rule safe_rate(part Int, total Int) Int\n'
            '    (part * 100) div total\n'
            'end\n\n'
            'rule main(sys)\n'
            '    a = Int(sys.args[0]).or(0)\n'
            '    b = Int(sys.args[1]).or(0)\n'
            '    sys.print(f"{safe_rate(a, b)}")\n'
            'end\n'
        )
    task = (
        "Update `safe_rate(part, total)` so that: if `total <= 0` or `part <= 0`, return `0`; "
        "if `part >= total`, return `100`; otherwise return `(part * 100) div total` (integer floor division)."
    )
    oracles = [("25", "100", "25"), ("0", "0", "0"), ("10", "0", "0"), ("-5", "100", "0"), ("150", "100", "100"), ("1", "3", "33")]
    return py_path, hua_path, task, oracles


def make_large_file_edit_files(d):
    """Generates a realistic ~40 KB module (~100 helper functions + 1 target function) in both Python & Hooah."""
    py_path = os.path.join(d, "large_mod.py")
    hua_path = os.path.join(d, "large_mod.hua")
    py_lines = ["TAX_BPS = 825\n"]
    hua_lines = ["TAX_BPS = 825\n"]
    for i in range(120):
        py_lines.append(
            f"# billing helper {i}: computes tiered fee adjustment for code group {i}\n"
            f"def fee_tier_{i}(amount: int, weight: int) -> int:\n"
            f"    base = amount + (weight * {(i % 7) + 1})\n"
            f"    if base < 0:\n"
            f"        return 0\n"
            f"    cap = {1000 + i * 25}\n"
            f"    if base > cap:\n"
            f"        return cap\n"
            f"    return base + {(i % 11)}\n\n"
        )
        hua_lines.append(
            f"// billing helper {i}: computes tiered fee adjustment for code group {i}\n"
            f"rule fee_tier_{i}(amount Int, weight Int) Int\n"
            f"    base = amount + (weight * {(i % 7) + 1})\n"
            f"    if base < 0\n"
            f"        return 0\n"
            f"    end\n"
            f"    cap = {1000 + i * 25}\n"
            f"    if base > cap\n"
            f"        return cap\n"
            f"    end\n"
            f"    base + {(i % 11)}\n"
            f"end\n\n"
        )
    py_lines.append(
        'def apply_tax(subtotal: int, exempt: bool) -> int:\n'
        '    if exempt:\n'
        '        return subtotal\n'
        '    return subtotal + (subtotal * TAX_BPS) // 10000\n\n'
        'if __name__ == "__main__":\n'
        '    import sys\n'
        '    sub = int(sys.argv[1])\n'
        '    ex = sys.argv[2] == "true"\n'
        '    print(apply_tax(sub, ex))\n'
    )
    hua_lines.append(
        '// apply sales tax in basis points (TAX_BPS)\n'
        '>> apply_tax(10000, false) == 10825\n'
        '>> apply_tax(10000, true) == 10000\n'
        'rule apply_tax(subtotal Int, exempt Bool) Int\n'
        '    if exempt\n'
        '        return subtotal\n'
        '    end\n'
        '    subtotal + ((subtotal * TAX_BPS) div 10000)\n'
        'end\n\n'
        'rule main(sys)\n'
        '    sub = Int(sys.args[0]).or(0)\n'
        '    ex = sys.args[1] == "true"\n'
        '    sys.print(f"{apply_tax(sub, ex)}")\n'
        'end\n'
    )
    with open(py_path, "w", encoding="utf-8") as f:
        f.write("".join(py_lines))
    with open(hua_path, "w", encoding="utf-8") as f:
        f.write("".join(hua_lines))
    task = (
        "Update `apply_tax(subtotal, exempt)` so that: if `subtotal <= 0`, return `0`; "
        "if `exempt` is true, return `subtotal`; if `subtotal >= 100000`, cap the tax at `8000` cents "
        "(so return `subtotal + 8000`); otherwise return `subtotal + ((subtotal * TAX_BPS) div 10000)`."
    )
    oracles = [
        ("10000", "false", "10825"),
        ("10000", "true", "10000"),
        ("0", "false", "0"),
        ("-500", "false", "0"),
        ("200000", "false", "208000"),
        ("200000", "true", "200000"),
    ]
    return py_path, hua_path, task, oracles


def make_refactor_files(d):
    py_dir = os.path.join(d, "py_ref")
    hua_dir = os.path.join(d, "hua_ref")
    os.makedirs(py_dir, exist_ok=True)
    os.makedirs(hua_dir, exist_ok=True)
    py_models = os.path.join(py_dir, "models.py")
    py_cli = os.path.join(py_dir, "cli.py")
    with open(py_models, "w", encoding="utf-8") as f:
        f.write(
            'from dataclasses import dataclass\n\n'
            '@dataclass\n'
            'class LineItem:\n'
            '    qty: int\n'
            '    unit_cents: int\n\n'
            'def line_total(it: LineItem) -> int:\n'
            '    if it.qty <= 0 or it.unit_cents <= 0:\n'
            '        return 0\n'
            '    return it.qty * it.unit_cents\n'
        )
    with open(py_cli, "w", encoding="utf-8") as f:
        f.write(
            'import sys\n'
            'from models import LineItem, line_total\n\n'
            'def run_line(qty: int, cents: int) -> str:\n'
            '    return str(line_total(LineItem(qty, cents)))\n\n'
            'if __name__ == "__main__":\n'
            '    print(run_line(int(sys.argv[1]), int(sys.argv[2])))\n'
        )
    hua_models = os.path.join(hua_dir, "models.hua")
    hua_cli = os.path.join(hua_dir, "cli.hua")
    with open(hua_models, "w", encoding="utf-8") as f:
        f.write(
            'data LineItem\n'
            '    qty Int\n'
            '    unit_cents Int\n'
            'end\n\n'
            '// line item total in cents\n'
            '>> line_total(LineItem(2, 500)) == 1000\n'
            'rule line_total(it LineItem) Int\n'
            '    if it.qty <= 0 or it.unit_cents <= 0\n'
            '        return 0\n'
            '    end\n'
            '    it.qty * it.unit_cents\n'
            'end\n'
        )
    with open(hua_cli, "w", encoding="utf-8") as f:
        f.write(
            'use models\n\n'
            '>> run_line(2, 500) == "1000"\n'
            'rule run_line(qty Int, cents Int) Text\n'
            '    Text(models.line_total(models.LineItem(qty, cents)))\n'
            'end\n\n'
            'rule main(sys)\n'
            '    q = Int(sys.args[0]).or(0)\n'
            '    c = Int(sys.args[1]).or(0)\n'
            '    sys.print(run_line(q, c))\n'
            'end\n'
        )
    task = (
        "Add `discount_bps Int` (basis points 0..10000) to `LineItem`: "
        "1) In `line_total(it)`, if `discount_bps < 0` or `discount_bps > 10000`, return `-1`; "
        "if `qty <= 0` or `unit_cents <= 0`, return `0`; otherwise return `(qty * unit_cents * (10000 - discount_bps)) // 10000` (integer `div`). "
        "2) Update `run_line(qty, cents, disc)` and `main` to take 3rd CLI arg `disc` (default `0` if omitted) and print `ERR` when `line_total < 0`, else the integer total."
    )
    oracles = [
        ("2", "500", "0", "1000"),
        ("2", "500", "2500", "750"),
        ("2", "500", "10000", "0"),
        ("2", "500", "-1", "ERR"),
        ("2", "500", "10001", "ERR"),
        ("0", "500", "1000", "0"),
    ]
    return (py_models, py_cli), (hua_models, hua_cli), task, oracles


# ---- Runners --------------------------------------------------------------------------------------------------------

def check_py_oracles(py_entry, oracles):
    for row in oracles:
        args, want = list(row[:-1]), row[-1]
        p = subprocess.run([sys.executable, py_entry] + args, capture_output=True, text=True, timeout=10)
        if p.returncode != 0 or p.stdout.strip() != want:
            return False, f"args={args} got={p.stdout.strip()!r} rc={p.returncode} err={p.stderr.strip()[:120]!r} want={want!r}"
    return True, "ok"


def check_hua_oracles(hua_entry, oracles, work_dir):
    exe = os.path.join(work_dir, "oracle_bin.exe")
    rc, out = run_hua_driver(["build", hua_entry, "-o", exe])
    if rc != 0:
        return False, f"build failed: {out[:200]}"
    for row in oracles:
        args, want = list(row[:-1]), row[-1]
        p = subprocess.run([exe] + args, capture_output=True, text=True, timeout=10)
        if p.returncode != 0 or p.stdout.strip() != want:
            return False, f"args={args} got={p.stdout.strip()!r} rc={p.returncode} err={p.stderr.strip()[:120]!r} want={want!r}"
    return True, "ok"


def _replace_py_func(src, func_name, new_func):
    """Splice an updated top-level `def func_name(...)` cleanly into a Python file."""
    pat = re.compile(rf"^def {re.escape(func_name)}\b.*?(?=^\S|\Z)", re.M | re.S)
    if not pat.search(src):
        return None
    return pat.sub(new_func.strip() + "\n\n", src, count=1)


def run_py_single(provider, model, py_path, func_name, task, oracles, dry_run, max_repairs, no_think=False):
    orig_src = open(py_path, encoding="utf-8").read()
    sys_p = f"You are editing a single Python function `{func_name}` inside a file. Output ONLY the updated `def {func_name}(...):` function, no prose."
    base_u = f"Task: {task}\n\nCurrent file ({os.path.basename(py_path)}):\n```python\n{orig_src}\n```"
    if dry_run:
        return {"lang": "python", "prompt_chars": len(sys_p) + len(base_u), "est_input_tokens": (len(sys_p) + len(base_u)) // 4}
    totals, t0 = {}, time.perf_counter()
    u_prompt = base_u
    for att in range(1, max_repairs + 2):
        raw, usage = call_llm(provider, model, sys_p, u_prompt, no_think=no_think)
        _add_usage(totals, usage)
        code = strip_fences(raw)
        patched = _replace_py_func(orig_src, func_name, code) if f"def {func_name}" in code else None
        if patched is None:
            patched = code + "\n"
        with open(py_path, "w", encoding="utf-8") as f:
            f.write(patched)
        comp = subprocess.run([sys.executable, "-m", "py_compile", py_path], capture_output=True, text=True)
        if comp.returncode != 0:
            u_prompt = f"{base_u}\n\nPrevious function failed syntax check:\n{comp.stderr}\nOutput ONLY the fixed `def {func_name}(...):` function."
            continue
        ok, msg = check_py_oracles(py_path, oracles)
        if ok:
            return {"lang": "python", "ok": True, "attempts": att, "wall_s": round(time.perf_counter() - t0, 2), **totals}
        u_prompt = f"{base_u}\n\nPrevious function failed test:\n{msg}\nOutput ONLY the fixed `def {func_name}(...):` function."
    return {"lang": "python", "ok": False, "attempts": max_repairs + 1, "wall_s": round(time.perf_counter() - t0, 2), **totals}


def run_hua_single(provider, model, hua_path, rule_name, task, oracles, dry_run, max_repairs, work_dir, no_think=False):
    _, core = run_hua_bin(["fm", "--brief"])
    _, ctx = run_hua_bin(["context", hua_path, rule_name, "--no-core"])
    sys_p = f"You are editing a single Hooah rule. Output ONLY the updated rule (with // comment and >> tests), no prose.\n\n{core}"
    base_u = f"Task: {task}\n\nRule Context:\n{ctx}"
    if dry_run:
        return {"lang": "hooah", "prompt_chars": len(sys_p) + len(base_u), "est_input_tokens": (len(sys_p) + len(base_u)) // 4, "slice_chars": len(ctx)}
    totals, t0, last_err = {}, time.perf_counter(), ""
    u_prompt = base_u
    for att in range(1, max_repairs + 2):
        raw, usage = call_llm(provider, model, sys_p, u_prompt, no_think=no_think)
        _add_usage(totals, usage)
        reply = strip_fences(raw)
        body_f = os.path.join(work_dir, f"body_{att}.hua")
        with open(body_f, "w", encoding="utf-8") as f:
            f.write(reply + "\n")
        prc, pout = run_hua_driver(["patch", hua_path, rule_name, "--body-file", body_f])
        if prc != 0:
            last_err = _err_summary(pout)
            u_prompt = f"{base_u}\n\nYour previous patch:\n```hua\n{reply}\n```\n\nFailed:\n{pout}\nOutput ONLY the corrected rule."
            continue
        ok, msg = check_hua_oracles(hua_path, oracles, work_dir)
        if ok:
            return {"lang": "hooah", "ok": True, "attempts": att, "wall_s": round(time.perf_counter() - t0, 2), **totals}
        last_err = msg[:220]
        u_prompt = f"{base_u}\n\nYour previous patch compiled & passed local tests, but failed external test:\n{msg}\nOutput ONLY the corrected rule."
    return {"lang": "hooah", "ok": False, "attempts": max_repairs + 1, "wall_s": round(time.perf_counter() - t0, 2), "last_error": last_err, **totals}


def run_py_refactor(provider, model, paths, task, oracles, dry_run, max_repairs, no_think=False):
    py_models, py_cli = paths
    s1 = open(py_models, encoding="utf-8").read()
    s2 = open(py_cli, encoding="utf-8").read()
    sys_p = 'Output ONLY valid JSON: {"models.py": "<full file>", "cli.py": "<full file>"}. No prose.'
    base_u = f"Task: {task}\n\n=== models.py ===\n{s1}\n\n=== cli.py ===\n{s2}"
    if dry_run:
        return {"lang": "python", "prompt_chars": len(sys_p) + len(base_u), "est_input_tokens": (len(sys_p) + len(base_u)) // 4}
    totals, t0 = {}, time.perf_counter()
    u_prompt = base_u
    for att in range(1, max_repairs + 2):
        raw, usage = call_llm(provider, model, sys_p, u_prompt, no_think=no_think)
        _add_usage(totals, usage)
        try:
            obj = json.loads(strip_fences(raw))
            open(py_models, "w", encoding="utf-8").write(obj["models.py"])
            open(py_cli, "w", encoding="utf-8").write(obj["cli.py"])
        except Exception as e:
            u_prompt = f"{base_u}\n\nInvalid JSON: {e}. Output ONLY JSON with keys 'models.py' and 'cli.py'."
            continue
        ok, msg = check_py_oracles(py_cli, oracles)
        if ok:
            return {"lang": "python", "ok": True, "attempts": att, "wall_s": round(time.perf_counter() - t0, 2), **totals}
        u_prompt = f"{base_u}\n\nFailed oracle: {msg}\nOutput ONLY corrected JSON."
    return {"lang": "python", "ok": False, "attempts": max_repairs + 1, "wall_s": round(time.perf_counter() - t0, 2), **totals}


def run_hua_refactor(provider, model, paths, task, oracles, dry_run, max_repairs, work_dir, no_think=False):
    hua_models, hua_cli = paths
    _, core = run_hua_bin(["fm", "--brief"])
    _, outl = run_hua_bin(["outline", hua_cli, "--project"])
    _, imp = run_hua_bin(["impact", hua_cli, "LineItem"])
    _, c1 = run_hua_bin(["context", hua_models, "line_total", "--entry", hua_cli, "--no-core"])
    _, c2 = run_hua_bin(["context", hua_cli, "run_line", "--no-core"])
    _, c3 = run_hua_bin(["context", hua_cli, "main", "--no-core"])
    sys_p = (
        'Output ONLY valid JSON for `hua patch --batch`: {"edits":[{"file":"<path>","target":"<name>","body":"<full item>"}]}. '
        f'Use exact paths `{hua_models}` and `{hua_cli}`.\n\n{core}'
    )
    base_u = f"Task: {task}\n\n=== outline ===\n{outl}\n\n=== impact LineItem ===\n{imp}\n\n{c1}\n\n{c2}\n\n{c3}"
    if dry_run:
        return {"lang": "hooah", "prompt_chars": len(sys_p) + len(base_u), "est_input_tokens": (len(sys_p) + len(base_u)) // 4}
    totals, t0, last_err = {}, time.perf_counter(), ""
    u_prompt = base_u
    for att in range(1, max_repairs + 2):
        raw, usage = call_llm(provider, model, sys_p, u_prompt, no_think=no_think)
        _add_usage(totals, usage)
        plan_f = os.path.join(work_dir, f"batch_{att}.json")
        try:
            obj = json.loads(strip_fences(raw))
            with open(plan_f, "w", encoding="utf-8") as f:
                json.dump(obj, f)
        except Exception as e:
            last_err = f"Invalid JSON: {e}"
            u_prompt = f"{base_u}\n\nInvalid JSON: {e}. Output ONLY valid batch JSON."
            continue
        prc, pout = run_hua_driver(["patch", "--batch", plan_f, "--entry", hua_cli])
        if prc != 0:
            last_err = _err_summary(pout)
            u_prompt = f"{base_u}\n\nBatch patch failed:\n{pout}\nOutput ONLY corrected batch JSON."
            continue
        ok, msg = check_hua_oracles(hua_cli, oracles, work_dir)
        if ok:
            return {"lang": "hooah", "ok": True, "attempts": att, "wall_s": round(time.perf_counter() - t0, 2), **totals}
        last_err = msg[:220]
        u_prompt = f"{base_u}\n\nFailed oracle: {msg}\nOutput ONLY corrected batch JSON."
    return {"lang": "hooah", "ok": False, "attempts": max_repairs + 1, "wall_s": round(time.perf_counter() - t0, 2), "last_error": last_err, **totals}


def _print_row(name, r):
    tot = r.get("input_tokens", 0) + r.get("output_tokens", 0)
    print(
        f"{name:<16} {r['lang']:<7} {'PASS' if r.get('ok') else 'FAIL':<5} "
        f"{r.get('attempts', 0):>3} {r.get('input_tokens', 0):>8,} {r.get('cached_tokens', 0):>7,} "
        f"{r.get('output_tokens', 0):>8,} {tot:>8,} {r.get('wall_s', 0):>6.1f}",
        flush=True,
    )
    if not r.get("ok") and r.get("last_error"):
        print(f"    -> err: {r['last_error'].splitlines()[0][:140]}", flush=True)


def main():
    ap = argparse.ArgumentParser(description="Live Python-vs-Hooah Agent Token A/B Benchmark")
    ap.add_argument("--provider", choices=["ollama", "anthropic", "openai", "gemini"], default="ollama")
    ap.add_argument("--model", default=os.environ.get("OLLAMA_MODEL", "qwen3.5:9b"))
    ap.add_argument("--py-model", default=None, help="Optional override model for Python side")
    ap.add_argument("--hua-model", default=None, help="Optional override model for Hooah side")
    ap.add_argument("--no-think", action="store_true", help="Pass think=false to Ollama (faster on Qwen 3.5/4)")
    ap.add_argument("--max-repairs", type=int, default=2)
    ap.add_argument("--dry-run", action="store_true", help="Print exact prompt/context budgets with 0 LLM calls")
    ap.add_argument("--out", default=os.path.join(REPO_ROOT, "build", "bench", "token_ab_results.json"))
    args = ap.parse_args()

    py_m = args.py_model or args.model
    hua_m = args.hua_model or args.model

    if not args.dry_run:
        print(f"Models: python={args.provider}:{py_m} | hooah={args.provider}:{hua_m} (no_think={args.no_think})", flush=True)
        print(f"{'Task':<16} {'Lang':<7} {'Pass':<5} {'Try':>3} {'In Tok':>8} {'Cache':>7} {'Out Tok':>8} {'Total':>8} {'Sec':>6}", flush=True)
        print("-" * 76, flush=True)

    work = tempfile.mkdtemp(prefix="hua_ab_")
    results = []
    try:
        # 1. small_edit
        py1, hua1, t1, o1 = make_small_edit_files(work)
        r1_py = run_py_single(args.provider, py_m, py1, "safe_rate", t1, o1, args.dry_run, args.max_repairs, args.no_think)
        if not args.dry_run:
            _print_row("small_edit", r1_py)
        r1_hua = run_hua_single(args.provider, hua_m, hua1, "safe_rate", t1, o1, args.dry_run, args.max_repairs, work, args.no_think)
        if not args.dry_run:
            _print_row("small_edit", r1_hua)
        results.append(("small_edit", r1_py, r1_hua))

        # 2. large_file_edit (~32 KB module)
        py2, hua2, t2, o2 = make_large_file_edit_files(work)
        r2_py = run_py_single(args.provider, py_m, py2, "apply_tax", t2, o2, args.dry_run, args.max_repairs, args.no_think)
        if not args.dry_run:
            _print_row("large_file_edit", r2_py)
        r2_hua = run_hua_single(args.provider, hua_m, hua2, "apply_tax", t2, o2, args.dry_run, args.max_repairs, work, args.no_think)
        if not args.dry_run:
            _print_row("large_file_edit", r2_hua)
        results.append(("large_file_edit", r2_py, r2_hua))

        # 3. refactor_batch (2 files, data + callers)
        py3, hua3, t3, o3 = make_refactor_files(work)
        r3_py = run_py_refactor(args.provider, py_m, py3, t3, o3, args.dry_run, args.max_repairs, args.no_think)
        if not args.dry_run:
            _print_row("refactor_batch", r3_py)
        r3_hua = run_hua_refactor(args.provider, hua_m, hua3, t3, o3, args.dry_run, args.max_repairs, work, args.no_think)
        if not args.dry_run:
            _print_row("refactor_batch", r3_hua)
        results.append(("refactor_batch", r3_py, r3_hua))
    finally:
        shutil.rmtree(work, ignore_errors=True)

    if args.dry_run:
        print(f"{'Task':<18} {'Python Prompt (~tok)':>22} {'Hooah Prompt (~tok)':>22} {'Ratio (Py/Hua)':>16}")
        print("-" * 82)
        for name, rp, rh in results:
            ratio = rp["est_input_tokens"] / max(rh["est_input_tokens"], 1)
            print(f"{name:<18} {rp['est_input_tokens']:>22,} {rh['est_input_tokens']:>22,} {ratio:>15.2f}x")
    else:
        os.makedirs(os.path.dirname(args.out), exist_ok=True)
        with open(args.out, "w", encoding="utf-8") as f:
            json.dump({"provider": args.provider, "py_model": py_m, "hua_model": hua_m, "results": results}, f, indent=2)
        print(f"\nSaved JSON report: {args.out}")


if __name__ == "__main__":
    main()
