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
HUA_CMD = os.path.join(REPO_ROOT, "hua.cmd" if IS_WIN else "hua.sh")


def run_hua(args):
    cmd = (["cmd", "/c", HUA_CMD] if IS_WIN else ["sh", HUA_CMD]) + args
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
        url = f"https://generativelanguage.googleapis.com/v1beta/models/{m}:generateContent?key={os.environ['GEMINI_API_KEY']}"
        req = urllib.request.Request(
            url,
            data=json.dumps({
                "systemInstruction": {"parts": [{"text": system_prompt}]},
                "contents": [{"role": "user", "parts": [{"text": user_prompt}]}],
            }).encode("utf-8"),
            headers={"content-type": "application/json"},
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

    raise RuntimeError("Set ANTHROPIC_API_KEY, OPENAI_API_KEY, or GEMINI_API_KEY (or use --dry-run)")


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


def _patch_rule_loop(file_path, rule_name, sys_prompt, user_prompt, model, max_repairs, totals):
    for attempt in range(1, max_repairs + 2):
        raw, usage = call_llm(sys_prompt, user_prompt, model)
        _log_usage(f"{rule_name}#{attempt}", usage, totals)
        reply = strip_fences(raw)
        with tempfile.NamedTemporaryFile("w", suffix=".hua", delete=False, encoding="utf-8") as tf:
            tf.write(reply)
            tpath = tf.name
        try:
            prc, pout = run_hua(["patch", file_path, rule_name, "--body-file", tpath])
        finally:
            try:
                os.unlink(tpath)
            except OSError:
                pass
        if prc == 0:
            print(f"[{rule_name}] attempt {attempt}: {pout}")
            return True
        print(f"[{rule_name}] attempt {attempt} failed:\n{pout}", file=sys.stderr)
        user_prompt = (
            f"Your previous patch:\n```hua\n{reply}\n```\n\n"
            f"Failed with:\n{pout}\n\n"
            f"Fix the rule and output ONLY the corrected rule."
        )
    return False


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
    totals = {}
    ok = _patch_rule_loop(args.file, args.rule, sys_prompt, user_prompt, args.model, args.max_repairs, totals)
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
    topics = ["--topic", args.topics] if args.topics else ["--brief"]
    _, fm = run_hua(["fm"] + topics)
    sys_prompt = f"Output ONLY valid Hooah code (no markdown fences). Define data/choice/const and rule stubs using `todo` for bodies, plus `>>` tests.\n\n{fm}"
    user_prompt = f"Create an outline with types, rule signatures, `>>` tests, and `todo` bodies for:\n{args.spec}"
    if args.dry_run:
        print(json.dumps({"system_chars": len(sys_prompt), "user_chars": len(user_prompt)}, indent=2))
        return 0
    totals = {}
    raw_outline, usage = call_llm(sys_prompt, user_prompt, args.model)
    _log_usage("outline", usage, totals)
    outline_code = strip_fences(raw_outline)
    with open(args.file, "w", encoding="utf-8") as f:
        f.write(outline_code + "\n")
    rc, chk = run_hua(["check", args.file])
    if rc != 0:
        print(f"Outline check failed:\n{chk}", file=sys.stderr)
        print(f"[tokens:total] {json.dumps(totals)}", file=sys.stderr)
        return rc
    todo_rules = _find_todo_rules(outline_code)
    print(f"Outline checked cleanly; filling {len(todo_rules)} rule(s): {', '.join(todo_rules)}")
    rule_sys = f"You are implementing a single Hooah rule from a checked outline. Output ONLY the complete rule (with // comment and >> tests), no prose.\n\n{fm}"
    for rname in todo_rules:
        crc, ctx = run_hua(["context", args.file, rname, "--no-core"])
        if crc != 0:
            print(ctx, file=sys.stderr)
            return crc
        u_prompt = f"Spec:\n{args.spec}\n\nImplement rule `{rname}` (replacing `todo`):\n{ctx}"
        if not _patch_rule_loop(args.file, rname, rule_sys, u_prompt, args.model, args.max_repairs, totals):
            print(f"[tokens:total] {json.dumps(totals)}", file=sys.stderr)
            return 1
    print(f"[tokens:total] {json.dumps(totals)}", file=sys.stderr)
    return 0


def main():
    p = argparse.ArgumentParser(description="Rule-scoped Hooah editor")
    sub = p.add_subparsers(dest="cmd", required=True)
    pe = sub.add_parser("edit")
    pe.add_argument("file")
    pe.add_argument("rule")
    pe.add_argument("--task", required=True)
    pe.add_argument("--model", default=None)
    pe.add_argument("--max-repairs", type=int, default=2)
    pe.add_argument("--dry-run", action="store_true")
    pg = sub.add_parser("greenfield")
    pg.add_argument("file")
    pg.add_argument("--spec", required=True)
    pg.add_argument("--topics", default="")
    pg.add_argument("--model", default=None)
    pg.add_argument("--max-repairs", type=int, default=2)
    pg.add_argument("--dry-run", action="store_true")
    args = p.parse_args()
    if args.cmd == "edit":
        sys.exit(cmd_edit(args))
    if args.cmd == "greenfield":
        sys.exit(cmd_greenfield(args))


if __name__ == "__main__":
    main()
