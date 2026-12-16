#!/usr/bin/env python3
"""Fast 6-tool MCP stdio server for Hooah: hua_outline, hua_context, hua_impact, hua_fm, hua_patch, hua_test."""

import json
import os
import subprocess
import sys
import tempfile

REPO_ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
IS_WIN = os.name == "nt"
HUA_BIN = os.path.join(REPO_ROOT, "bin", "hua.exe" if IS_WIN else "hua")
HUA_PS1 = os.path.join(REPO_ROOT, "hua.ps1")
HUA_SH = os.path.join(REPO_ROOT, "hua.sh")


def _driver_cmd(args):
    if IS_WIN:
        return ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", HUA_PS1] + args
    return ["sh", HUA_SH] + args


def _run_bin(args):
    """Run bin/hua directly (~15ms, skips PowerShell wrapper overhead) for pure compiler commands."""
    cmd = [HUA_BIN] + args if os.path.isfile(HUA_BIN) else _driver_cmd(args)
    proc = subprocess.run(cmd, cwd=REPO_ROOT, capture_output=True, text=True, encoding="utf-8", errors="replace")
    out = (proc.stdout or "") + (("\n" + proc.stderr) if proc.stderr else "")
    return proc.returncode, out.strip()


def _run_driver(args):
    """Run hua.ps1/hua.sh driver for commands that compile & execute C tests/fuzzing."""
    proc = subprocess.run(_driver_cmd(args), cwd=REPO_ROOT, capture_output=True, text=True, encoding="utf-8", errors="replace")
    out = (proc.stdout or "") + (("\n" + proc.stderr) if proc.stderr else "")
    return proc.returncode, out.strip()


TOOLS = [
    {
        "name": "hua_outline",
        "description": "Compact compiler-verified outline of a .hua file or whole project (--project), omitting >> tests by default.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "file": {"type": "string", "description": "Path to .hua file"},
                "project": {"type": "boolean", "description": "Outline all project modules", "default": False},
                "with_tests": {"type": "boolean", "description": "Include >> tests", "default": False},
            },
            "required": ["file"],
        },
    },
    {
        "name": "hua_context",
        "description": "One-shot rule/type context: uses, exact source span, referenced types/consts, callee/caller signatures, and slim FM + plugin docs.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "file": {"type": "string", "description": "Path to .hua file"},
                "name": {"type": "string", "description": "Rule name (or type name if is_type=true)"},
                "is_type": {"type": "boolean", "default": False},
                "no_core": {"type": "boolean", "default": True},
                "entry": {"type": "string", "description": "Optional entry .hua file to resolve cross-module callers"},
            },
            "required": ["file", "name"],
        },
    },
    {
        "name": "hua_impact",
        "description": "List every definition and cross-module reference site of a rule, data, choice, variant, or const.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "entry": {"type": "string", "description": "Entry .hua file"},
                "symbol": {"type": "string", "description": "Symbol or mod.symbol"},
            },
            "required": ["entry", "symbol"],
        },
    },
    {
        "name": "hua_fm",
        "description": "Fetch concise Hooah Field Manual: brief core (--brief), cold-start topics (e.g. 'fs,json,http'), or per-file brief chunks.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "brief": {"type": "boolean", "default": True},
                "topics": {"type": "string", "description": "Comma-separated topic names (e.g. 'fs,json,flags')"},
                "file": {"type": "string", "description": "Optional .hua file to detect needed chunks from"},
            },
        },
    },
    {
        "name": "hua_patch",
        "description": "Atomically replace/add a rule, data, choice, const, or use import—or apply an atomic multi-item/multi-file batch (`edits`)—then format, type-check, run tests + boundary fuzzing + differential diff before committing.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "file": {"type": "string", "description": "Path to .hua file (optional when every item in `edits` specifies `file`)"},
                "rule_name": {"type": "string", "description": "Target name (rule, data, choice, const, or 'use') for single edit"},
                "target": {"type": "string", "description": "Alias for rule_name"},
                "body": {"type": "string", "description": "Complete item text (with optional // comment and >> tests)"},
                "edits": {
                    "type": "array",
                    "description": "Atomic batch of edits: [{file?, target, body, add?}] applied & checked together",
                    "items": {
                        "type": "object",
                        "properties": {
                            "file": {"type": "string"},
                            "target": {"type": "string"},
                            "body": {"type": "string"},
                            "add": {"type": "boolean"},
                        },
                        "required": ["target", "body"],
                    },
                },
                "add": {"type": "boolean", "default": False},
                "no_test": {"type": "boolean", "default": False},
                "entry": {"type": "string", "description": "Optional entry .hua file to check/test the whole bundle"},
            },
        },
    },
    {
        "name": "hua_test",
        "description": "Run >> examples (and optional signature-driven boundary fuzzing) on a .hua file.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "file": {"type": "string", "description": "Path to .hua file"},
                "fuzz": {"type": "boolean", "default": False},
            },
            "required": ["file"],
        },
    },
]


def _call_tool(name, args):
    if name == "hua_outline":
        cli = ["outline", args["file"]]
        if args.get("project"):
            cli.append("--project")
        if args.get("with_tests"):
            cli.append("--with-tests")
        rc, txt = _run_bin(cli)
        return txt, rc != 0
    if name == "hua_context":
        cli = ["context", args["file"], args["name"]]
        if args.get("is_type"):
            cli.append("--type")
        if args.get("no_core", True):
            cli.append("--no-core")
        if args.get("entry"):
            cli.extend(["--entry", args["entry"]])
        rc, txt = _run_bin(cli)
        return txt, rc != 0
    if name == "hua_impact":
        rc, txt = _run_bin(["impact", args["entry"], args["symbol"]])
        return txt, rc != 0
    if name == "hua_fm":
        cli = ["fm"]
        if args.get("file"):
            cli.append(args["file"])
            if args.get("brief", True):
                cli.append("--brief")
        elif args.get("topics"):
            cli.extend(["--topic", args["topics"]])
        else:
            cli.append("--brief")
        rc, txt = _run_bin(cli)
        return txt, rc != 0
    if name == "hua_test":
        cli = ["test"]
        if args.get("fuzz"):
            cli.append("--fuzz")
        cli.append(args["file"])
        rc, txt = _run_driver(cli)
        return txt, rc != 0
    if name == "hua_patch":
        no_test = bool(args.get("no_test"))
        runner = _run_bin if no_test else _run_driver
        if args.get("edits"):
            with tempfile.NamedTemporaryFile("w", suffix=".json", delete=False, encoding="utf-8") as tf:
                json.dump({"edits": args["edits"]}, tf)
                tpath = tf.name
            try:
                cli = ["patch"]
                if args.get("file"):
                    cli.append(args["file"])
                cli.extend(["--batch", tpath])
                if args.get("entry"):
                    cli.extend(["--entry", args["entry"]])
                if no_test:
                    cli.append("--no-test")
                rc, txt = runner(cli)
                return txt, rc != 0
            finally:
                try:
                    os.unlink(tpath)
                except OSError:
                    pass
        target = args.get("target") or args.get("rule_name")
        if not args.get("file") or not target or "body" not in args:
            return "hua_patch requires either `edits` or (`file`, `target`/`rule_name`, `body`)", True
        with tempfile.NamedTemporaryFile("w", suffix=".hua", delete=False, encoding="utf-8") as tf:
            tf.write(args["body"])
            tpath = tf.name
        try:
            cli = ["patch", args["file"], target, "--body-file", tpath]
            if args.get("add"):
                cli.append("--add")
            if args.get("entry"):
                cli.extend(["--entry", args["entry"]])
            if no_test:
                cli.append("--no-test")
            rc, txt = runner(cli)
            return txt, rc != 0
        finally:
            try:
                os.unlink(tpath)
            except OSError:
                pass
    return f"Unknown tool: {name}", True


def _reply(req_id, result=None, error=None):
    msg = {"jsonrpc": "2.0", "id": req_id}
    if error is not None:
        msg["error"] = error
    else:
        msg["result"] = result
    sys.stdout.write(json.dumps(msg) + "\n")
    sys.stdout.flush()


def main():
    for raw in sys.stdin:
        raw = raw.strip()
        if not raw:
            continue
        try:
            req = json.loads(raw)
        except json.JSONDecodeError as exc:
            _reply(None, error={"code": -32700, "message": f"Parse error: {exc}"})
            continue
        req_id = req.get("id")
        method = req.get("method", "")
        params = req.get("params") or {}
        if method == "initialize":
            _reply(req_id, {
                "protocolVersion": "2024-11-05",
                "capabilities": {"tools": {}},
                "serverInfo": {"name": "hua-mcp", "version": "0.2.0"},
            })
        elif method == "notifications/initialized":
            continue
        elif method == "tools/list":
            _reply(req_id, {"tools": TOOLS})
        elif method == "tools/call":
            txt, is_err = _call_tool(params.get("name", ""), params.get("arguments") or {})
            _reply(req_id, {"content": [{"type": "text", "text": txt}], "isError": is_err})
        elif req_id is not None:
            _reply(req_id, error={"code": -32601, "message": f"Method not found: {method}"})


if __name__ == "__main__":
    main()
