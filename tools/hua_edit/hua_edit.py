#!/usr/bin/env python3
"""Rule-scoped edit & outline-first greenfield runner for Hooah (A6)."""

import argparse
import json
import os
import re
import subprocess
import sys
import tempfile
import urllib.request

REPO_ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
IS_WIN = os.name == "nt"
HUA_PS1 = os.path.join(REPO_ROOT, "hua.ps1")
HUA_SH = os.path.join(REPO_ROOT, "hua.sh")


def run_hua(args):
    cmd = (["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", HUA_PS1] if IS_WIN else ["sh", HUA_SH]) + args
    proc = subprocess.run(cmd, cwd=REPO_ROOT, capture_output=True, text=True, encoding="utf-8", errors="replace")
    return proc.returncode, ((proc.stdout or "") + ("\n" + proc.stderr if proc.stderr else "")).strip()


def call_llm(system_prompt, user_prompt, model=None):
    """Call Anthropic, OpenAI, or Gemini HTTP API using env key. Returns (text, usage_dict)."""
    if os.environ.get("ANTHROPIC_API_KEY"):
        req = urllib.request.Request(
            "https://api.anthropic.com/v1/messages",
            data=json.dumps({
                "model": model or "claude-sonnet-4-20250514",
                "max_tokens": 2048,
                "system": [{"type": "text", "text": system_prompt, "cache_control": {"type": "ephemeral"}}],
                "messages": [{"role": "user", "content": user_prompt}],
            }).encode("utf-8"),
            headers={
                "x-api-key": os.environ["ANTHROPIC_API_KEY"],
                "anthropic-version": "2023-06-01",
                "content-type": "application/json",
            },
        )
        with urllib.request.urlopen(req, timeout=60) as resp:
            data = json.loads(resp.read().decode("utf-8"))
        u = data.get("usage", {})
        usage = {
            "input_tokens": u.get("input_tokens", 0) + u.get("cache_read_input_tokens", 0) + u.get("cache_creation_input_tokens", 0),
            "output_tokens": u.get("output_tokens", 0),
            "cached_tokens": u.get("cache_read_input_tokens", 0),
        }
        return data["content"][0]["text"], usage

    if os.environ.get("OPENAI_API_KEY"):
        req = urllib.request.Request(
            "https://api.openai.com/v1/chat/completions",
            data=json.dumps({
                "model": model or "gpt-4.1",
                "messages": [
                    {"role": "system", "content": system_prompt},
                    {"role": "user", "content": user_prompt},
                ],
            }).encode("utf-8"),
            headers={
                "Authorization": f"Bearer {os.environ['OPENAI_API_KEY']}",
                "content-type": "application/json",
            },
        )
        with urllib.request.urlopen(req, timeout=60) as resp:
            data = json.loads(resp.read().decode("utf-8"))
        u = data.get("usage", {})
        details = u.get("prompt_tokens_details") or {}
        usage = {
            "input_tokens": u.get("prompt_tokens", 0),
            "output_tokens": u.get("completion_tokens", 0),
            "cached_tokens": details.get("cached_tokens", 0),
        }
        return data["choices"][0]["message"]["content"], usage

    if os.environ.get("GEMINI_API_KEY"):
        m = model or "gemini-2.5-flash"
        url = f"https://generativelanguage.googleapis.com/v1beta/models/{m}:generateContent"
        req = urllib.request.Request(
            url,
            data=json.dumps({
                "systemInstruction": {"parts": [{"text": system_prompt}]},
                "contents": [{"role": "user", "parts": [{"text": user_prompt}]}],
            }).encode("utf-8"),
            headers={
                "content-type": "application/json",
                "x-goog-api-key": os.environ["GEMINI_API_KEY"],
            },
        )
        with urllib.request.urlopen(req, timeout=60) as resp:
            data = json.loads(resp.read().decode("utf-8"))
        u = data.get("usageMetadata", {})
        usage = {
            "input_tokens": u.get("promptTokenCount", 0),
            "output_tokens": u.get("candidatesTokenCount", 0),
            "cached_tokens": u.get("cachedContentTokenCount", 0),
        }
        return data["candidates"][0]["content"]["parts"][0]["text"], usage

    if os.environ.get("OLLAMA_MODEL") or (model and model.startswith("ollama:")):
        om = model[7:] if (model and model.startswith("ollama:")) else (model or os.environ["OLLAMA_MODEL"])
        host = os.environ.get("OLLAMA_HOST", "http://127.0.0.1:11434").rstrip("/")
        req = urllib.request.Request(
            f"{host}/api/chat",
            data=json.dumps({
                "model": om,
                "stream": False,
                "messages": [
                    {"role": "system", "content": system_prompt},
                    {"role": "user", "content": user_prompt},
                ],
            }).encode("utf-8"),
            headers={"content-type": "application/json"},
        )
        with urllib.request.urlopen(req, timeout=180) as resp:
            data = json.loads(resp.read().decode("utf-8"))
        usage = {
            "input_tokens": data.get("prompt_eval_count", 0),
            "output_tokens": data.get("eval_count", 0),
            "cached_tokens": 0,
        }
        return data["message"]["content"], usage

    raise RuntimeError("Set OLLAMA_MODEL, ANTHROPIC_API_KEY, OPENAI_API_KEY, or GEMINI_API_KEY (or use --dry-run)")


def strip_fences(txt):
    lines = txt.strip().splitlines()
    if lines and lines[0].startswith("```"):
        lines = lines[1:]
    if lines and lines[-1].startswith("```"):
        lines = lines[:-1]
    return "\n".join(lines).strip()


def _log_usage(tag, usage, totals):
    for k in ("input_tokens", "output_tokens", "cached_tokens"):
        totals[k] = totals.get(k, 0) + usage.get(k, 0)
    print(f"[tokens:{tag}] in={usage.get('input_tokens', 0)} out={usage.get('output_tokens', 0)} cached={usage.get('cached_tokens', 0)}", file=sys.stderr)


def _patch_rule_loop(file_path, rule_name, sys_prompt, base_prompt, model, max_repairs, totals, no_test=False, trace=None):
    user_prompt = base_prompt
    for attempt in range(1, max_repairs + 2):
        raw, usage = call_llm(sys_prompt, user_prompt, model)
        _log_usage(f"{rule_name}#{attempt}", usage, totals)
        reply = strip_fences(raw)
        with tempfile.NamedTemporaryFile("w", suffix=".hua", delete=False, encoding="utf-8") as tf:
            tf.write(reply)
            tpath = tf.name
        try:
            cli = ["patch", file_path, rule_name, "--body-file", tpath]
            if no_test:
                cli.append("--no-test")
            prc, pout = run_hua(cli)
        finally:
            try:
                os.unlink(tpath)
            except OSError:
                pass
        if trace is not None:
            trace.append({"rule": rule_name, "attempt": attempt, "ok": prc == 0, "usage": usage, "patch": reply, "output": pout})
        if prc == 0:
            print(f"[{rule_name}] attempt {attempt}: {pout}")
            return True
        print(f"[{rule_name}] attempt {attempt} failed:\n{pout}", file=sys.stderr)
        user_prompt = (
            f"{base_prompt}\n\n"
            f"Your previous patch:\n```hua\n{reply}\n```\n\n"
            f"Failed with:\n{pout}\n\n"
            f"Fix the rule and output ONLY the corrected rule."
        )
    return False


def _write_trace(args, kind, ok, totals, trace):
    log_path = getattr(args, "log", None) or (
        os.path.join(REPO_ROOT, "build", "hua_edit_trajectories.jsonl")
        if os.environ.get("HUA_LOG_TRAJECTORIES") == "1"
        else None
    )
    if not log_path:
        return
    os.makedirs(os.path.dirname(os.path.abspath(log_path)), exist_ok=True)
    rec = {"kind": kind, "file": args.file, "ok": ok, "totals": totals, "attempts": trace}
    with open(log_path, "a", encoding="utf-8") as lf:
        lf.write(json.dumps(rec) + "\n")


def cmd_edit(args):
    _, core = run_hua(["fm", "--brief"])
    rc, ctx = run_hua(["context", args.file, args.rule, "--no-core"])
    if rc != 0:
        print(ctx, file=sys.stderr)
        return rc
    sys_prompt = f"You are editing a single Hooah rule. Output ONLY the updated rule (with optional // comment and >> tests), no prose.\n\n{core}"
    user_prompt = f"Task: {args.task}\n\nRule Context:\n{ctx}"
    if args.dry_run:
        print(json.dumps({"system_chars": len(sys_prompt), "user_chars": len(user_prompt), "context_preview": ctx[:400]}, indent=2))
        return 0
    totals, trace = {}, []
    ok = _patch_rule_loop(args.file, args.rule, sys_prompt, user_prompt, args.model, args.max_repairs, totals, trace=trace)
    _write_trace(args, "edit", ok, totals, trace)
    print(f"[tokens:total] {json.dumps(totals)}", file=sys.stderr)
    return 0 if ok else 1


def _find_todo_rules(src):
    """Return rule names whose body contains `todo`."""
    todos = []
    cur = None
    for ln in src.splitlines():
        m = re.match(r"^\s*rule\s+([A-Za-z_][A-Za-z0-9_]*)\s*\(", ln)
        if m:
            cur = m.group(1)
        elif cur and re.match(r"^\s*todo\b", ln):
            todos.append(cur)
            cur = None
        elif cur and ln.strip() == "end":
            cur = None
    return todos


def cmd_greenfield(args):
    """Outline-first greenfield mode: generate & check types + rule stubs (todo) first, then patch each rule."""
    if os.path.exists(args.file) and not args.force and not args.dry_run:
        print(f"Refusing to overwrite existing file `{args.file}` (pass --force to overwrite)", file=sys.stderr)
        return 1
    topics = ["--topic", args.topics] if args.topics else ["--brief"]
    _, fm = run_hua(["fm"] + topics)
    sys_prompt = f"Output ONLY valid Hooah code (no markdown fences). Define data/choice/const and rule stubs using `todo` for bodies, plus `>>` tests.\n\n{fm}"
    base_outline = f"Create an outline with types, rule signatures, `>>` tests, and `todo` bodies for:\n{args.spec}"
    if args.dry_run:
        print(json.dumps({"system_chars": len(sys_prompt), "user_chars": len(base_outline)}, indent=2))
        return 0
    totals, trace = {}, []
    outline_prompt = base_outline
    outline_code = ""
    outline_ok = False
    for attempt in range(1, args.max_repairs + 2):
        raw_outline, usage = call_llm(sys_prompt, outline_prompt, args.model)
        _log_usage(f"outline#{attempt}", usage, totals)
        outline_code = strip_fences(raw_outline)
        with open(args.file, "w", encoding="utf-8") as f:
            f.write(outline_code + "\n")
        rc, chk = run_hua(["check", args.file])
        trace.append({"rule": "<outline>", "attempt": attempt, "ok": rc == 0, "usage": usage, "output": chk})
        if rc == 0:
            outline_ok = True
            break
        print(f"[outline] attempt {attempt} failed:\n{chk}", file=sys.stderr)
        outline_prompt = (
            f"{base_outline}\n\nYour previous outline:\n```hua\n{outline_code}\n```\n\n"
            f"Check failed with:\n{chk}\n\nOutput ONLY the corrected Hooah outline."
        )
    if not outline_ok:
        _write_trace(args, "greenfield", False, totals, trace)
        print(f"[tokens:total] {json.dumps(totals)}", file=sys.stderr)
        return 1
    todo_rules = _find_todo_rules(outline_code)
    print(f"Outline checked cleanly; filling {len(todo_rules)} rule(s): {', '.join(todo_rules)}")
    rule_sys = f"You are implementing a single Hooah rule from a checked outline. Output ONLY the complete rule (with // comment and >> tests), no prose.\n\n{fm}"
    for idx, rname in enumerate(todo_rules):
        crc, ctx = run_hua(["context", args.file, rname, "--no-core"])
        if crc != 0:
            print(ctx, file=sys.stderr)
            _write_trace(args, "greenfield", False, totals, trace)
            return crc
        u_prompt = f"Spec:\n{args.spec}\n\nImplement rule `{rname}` (replacing `todo`):\n{ctx}"
        # Skip running tests while sibling `todo` stubs still exist; full test+fuzz runs once the last rule is filled.
        has_remaining_todos = idx < len(todo_rules) - 1
        if not _patch_rule_loop(args.file, rname, rule_sys, u_prompt, args.model, args.max_repairs, totals, no_test=has_remaining_todos, trace=trace):
            _write_trace(args, "greenfield", False, totals, trace)
            print(f"[tokens:total] {json.dumps(totals)}", file=sys.stderr)
            return 1
    trc, tout = run_hua(["test", "--fuzz", args.file])
    print(tout)
    _write_trace(args, "greenfield", trc == 0, totals, trace)
    print(f"[tokens:total] {json.dumps(totals)}", file=sys.stderr)
    return trc


def main():
    p = argparse.ArgumentParser(description="Rule-scoped Hooah editor")
    sub = p.add_subparsers(dest="cmd", required=True)
    pe = sub.add_parser("edit")
    pe.add_argument("file")
    pe.add_argument("rule")
    pe.add_argument("--task", required=True)
    pe.add_argument("--model", default=None)
    pe.add_argument("--max-repairs", type=int, default=2)
    pe.add_argument("--log", default=None, help="Append JSONL trajectory record to path")
    pe.add_argument("--dry-run", action="store_true")
    pg = sub.add_parser("greenfield")
    pg.add_argument("file")
    pg.add_argument("--spec", required=True)
    pg.add_argument("--topics", default="")
    pg.add_argument("--model", default=None)
    pg.add_argument("--max-repairs", type=int, default=2)
    pg.add_argument("--log", default=None, help="Append JSONL trajectory record to path")
    pg.add_argument("--force", action="store_true", help="Allow overwriting an existing file")
    pg.add_argument("--dry-run", action="store_true")
    args = p.parse_args()
    if args.cmd == "edit":
        sys.exit(cmd_edit(args))
    if args.cmd == "greenfield":
        sys.exit(cmd_greenfield(args))


if __name__ == "__main__":
    main()
