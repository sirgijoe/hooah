#!/usr/bin/env python3
"""Minimal 4-tool MCP stdio server for Hooah: hua_outline, hua_context, hua_impact, hua_patch."""

import json
import os
import subprocess
import sys
import tempfile

REPO_ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
IS_WIN = os.name == "nt"
HUA_CMD = os.path.join(REPO_ROOT, "hua.cmd" if IS_WIN else "hua.sh")


def _run_hua(args):
    cmd = (["cmd", "/c", HUA_CMD] if IS_WIN else ["sh", HUA_CMD]) + args
    proc = subprocess.run(cmd, cwd=REPO_ROOT, capture_output=True, text=True, encoding="utf-8", errors="replace")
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
        "description": "One-shot rule/type context: exact source span, referenced types, callee/caller signatures, and slim FM.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "file": {"type": "string", "description": "Path to .hua file"},
                "name": {"type": "string", "description": "Rule name (or type name if is_type=true)"},
                "is_type": {"type": "boolean", "default": False},
                "no_core": {"type": "boolean", "default": True},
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
        "name": "hua_patch",
        "description": "Atomically replace or add a rule, format, type-check across the bundle, and run tests before writing.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "file": {"type": "string", "description": "Path to .hua file"},
                "rule_name": {"type": "string", "description": "Rule name to replace or add"},
                "body": {"type": "string", "description": "Complete rule (with optional // comment and >> tests)"},
                "add": {"type": "boolean", "default": False},
                "no_test": {"type": "boolean", "default": False},
            },
            "required": ["file", "rule_name", "body"],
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
        rc, txt = _run_hua(cli)
        return txt, rc != 0
    if name == "hua_context":
        cli = ["context", args["file"], args["name"]]
        if args.get("is_type"):
            cli.append("--type")
        if args.get("no_core", True):
            cli.append("--no-core")
        rc, txt = _run_hua(cli)
        return txt, rc != 0
    if name == "hua_impact":
        rc, txt = _run_hua(["impact", args["entry"], args["symbol"]])
        return txt, rc != 0
    if name == "hua_patch":
        with tempfile.NamedTemporaryFile("w", suffix=".hua", delete=False, encoding="utf-8") as tf:
            tf.write(args["body"])
            tpath = tf.name
        try:
            cli = ["patch", args["file"], args["rule_name"], "--body-file", tpath]
            if args.get("add"):
                cli.append("--add")
            if args.get("no_test"):
                cli.append("--no-test")
            rc, txt = _run_hua(cli)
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
        req = json.loads(raw)
        req_id = req.get("id")
        method = req.get("method", "")
        params = req.get("params") or {}
        if method == "initialize":
            _reply(req_id, {
                "protocolVersion": "2024-11-05",
                "capabilities": {"tools": {}},
                "serverInfo": {"name": "hua-mcp", "version": "0.1.0"},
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
