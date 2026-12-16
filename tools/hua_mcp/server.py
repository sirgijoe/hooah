#!/usr/bin/env python3
"""Confined, timeout-guarded 6-tool MCP stdio server for Hooah:
hua_outline, hua_context, hua_impact, hua_fm, hua_patch, hua_test.

Usage:
  python3 tools/hua_mcp/server.py [--root <workspace_dir>]
  (or set HUA_MCP_ROOT=<workspace_dir>; defaults to current working directory)
"""

import argparse
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
COMPILER_SRC = (REPO_ROOT / "compiler" / "src").resolve()
PLUGINS_DIR = (REPO_ROOT / "plugins").resolve()
IS_WIN = os.name == "nt"
HUA_BIN = REPO_ROOT / "bin" / ("hua.exe" if IS_WIN else "hua")
HUA_PS1 = REPO_ROOT / "hua.ps1"
HUA_SH = REPO_ROOT / "hua.sh"

BIN_TIMEOUT_SEC = 20
DRIVER_TIMEOUT_SEC = 60
WORK_ROOT = Path.cwd().resolve()


def _is_within(child: Path, parent: Path) -> bool:
    try:
        child.relative_to(parent)
        return True
    except ValueError:
        return False


def _confine_path(raw_path: str, for_write: bool = False) -> Path:
    if not raw_path or not isinstance(raw_path, str):
        raise ValueError("path is required")
    p = Path(raw_path)
    if not p.is_absolute():
        p = WORK_ROOT / p
    resolved = p.resolve()
    if not _is_within(resolved, WORK_ROOT):
        raise ValueError(f"path refused: `{raw_path}` resolves outside workspace root `{WORK_ROOT}`")
    if for_write and WORK_ROOT != REPO_ROOT:
        if _is_within(resolved, COMPILER_SRC) or _is_within(resolved, PLUGINS_DIR):
            raise ValueError(f"write refused: `{raw_path}` targets compiler/plugin sources outside workspace")
    return resolved


def _driver_cmd(args):
    if IS_WIN:
        return ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(HUA_PS1)] + args
    return ["sh", str(HUA_SH)] + args


def _sub_env():
    env = os.environ.copy()
    env["HUA_PATCH_ROOT"] = str(WORK_ROOT)
    return env


def _run_bin(args, timeout=BIN_TIMEOUT_SEC):
    """Run bin/hua directly (~15ms) for pure compiler commands, with a hard timeout."""
    cmd = [str(HUA_BIN)] + args if HUA_BIN.is_file() else _driver_cmd(args)
    try:
        proc = subprocess.run(
            cmd,
            cwd=str(WORK_ROOT),
            env=_sub_env(),
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=timeout,
        )
    except subprocess.TimeoutExpired:
        return 124, f"hua timed out after {timeout}s"
    out = (proc.stdout or "") + (("\n" + proc.stderr) if proc.stderr else "")
    return proc.returncode, out.strip()


def _run_driver(args, timeout=DRIVER_TIMEOUT_SEC):
    """Run hua.ps1/hua.sh driver for commands that compile & execute C tests/fuzzing, with a hard timeout."""
    try:
        proc = subprocess.run(
            _driver_cmd(args),
            cwd=str(WORK_ROOT),
            env=_sub_env(),
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=timeout,
        )
    except subprocess.TimeoutExpired:
        return 124, f"hua driver timed out after {timeout}s"
    out = (proc.stdout or "") + (("\n" + proc.stderr) if proc.stderr else "")
    return proc.returncode, out.strip()


TOOLS = [
    {
        "name": "hua_outline",
        "description": "Compact compiler-verified outline of a .hua file or whole project (--project), omitting >> tests by default.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "file": {"type": "string", "description": "Path to .hua file inside workspace root"},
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
                "file": {"type": "string", "description": "Path to .hua file inside workspace root"},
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
                "entry": {"type": "string", "description": "Entry .hua file inside workspace root"},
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
                "file": {"type": "string", "description": "Optional .hua file inside workspace root to detect needed chunks from"},
            },
        },
    },
    {
        "name": "hua_patch",
        "description": "Atomically replace/add a rule, data, choice, const, or use import—or apply an atomic multi-item/multi-file batch (`edits`)—preserving attached >> tests, checking bundle membership, and running tests + boundary fuzzing + differential diff before committing.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "file": {"type": "string", "description": "Path to .hua file inside workspace root (optional when every item in `edits` specifies `file`)"},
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
                "allow_fewer_tests": {"type": "boolean", "default": False},
                "allow_slow": {"type": "boolean", "default": False, "description": "Fuzz: a rule that only hits the step limit through slow recursion (naive fib) is a WARN, not a FAIL; real loops still fail"},
                "no_test": {"type": "boolean", "default": False},
                "entry": {"type": "string", "description": "Optional entry .hua file to check/test the whole bundle"},
            },
        },
    },
    {
        "name": "hua_test",
        "description": "Run >> examples (and optional signature-driven boundary fuzzing) on a .hua file inside workspace root.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "file": {"type": "string", "description": "Path to .hua file inside workspace root"},
                "fuzz": {"type": "boolean", "default": False},
                "allow_slow": {"type": "boolean", "default": False, "description": "With fuzz: slow recursion hitting the step limit is a WARN, not a FAIL; real loops still fail"},
            },
            "required": ["file"],
        },
    },
]


def _call_tool(name, args):
    try:
        if name == "hua_outline":
            f = str(_confine_path(args["file"]))
            cli = ["outline", f]
            if args.get("project"):
                cli.append("--project")
            if args.get("with_tests"):
                cli.append("--with-tests")
            rc, txt = _run_bin(cli)
            return txt, rc != 0
        if name == "hua_context":
            f = str(_confine_path(args["file"]))
            cli = ["context", f, args["name"]]
            if args.get("is_type"):
                cli.append("--type")
            if args.get("no_core", True):
                cli.append("--no-core")
            if args.get("entry"):
                cli.extend(["--entry", str(_confine_path(args["entry"]))])
            rc, txt = _run_bin(cli)
            return txt, rc != 0
        if name == "hua_impact":
            ent = str(_confine_path(args["entry"]))
            rc, txt = _run_bin(["impact", ent, args["symbol"]])
            return txt, rc != 0
        if name == "hua_fm":
            cli = ["fm"]
            if args.get("file"):
                cli.append(str(_confine_path(args["file"])))
                if args.get("brief", True):
                    cli.append("--brief")
            elif args.get("topics"):
                cli.extend(["--topic", args["topics"]])
            else:
                cli.append("--brief")
            rc, txt = _run_bin(cli)
            return txt, rc != 0
        if name == "hua_test":
            f = str(_confine_path(args["file"]))
            cli = ["test"]
            if args.get("fuzz"):
                cli.append("--fuzz")
            cli.append(f)
            if args.get("allow_slow"):
                cli.append("--allow-slow")
            rc, txt = _run_driver(cli)
            return txt, rc != 0
        if name == "hua_patch":
            no_test = bool(args.get("no_test"))
            runner = _run_bin if no_test else _run_driver
            entry_confined = str(_confine_path(args["entry"])) if args.get("entry") else None
            if "edits" in args and args["edits"] is not None:
                edits_in = args["edits"]
                if not isinstance(edits_in, list) or len(edits_in) == 0:
                    return "`edits` must be a non-empty list of objects", True
                default_f = str(_confine_path(args["file"], for_write=True)) if args.get("file") else None
                clean_edits = []
                for ed in edits_in:
                    if not isinstance(ed, dict) or not isinstance(ed.get("target"), str) or not isinstance(ed.get("body"), str):
                        return "each item in `edits` must be an object with string `target` and `body`", True
                    ef = ed.get("file")
                    if ef:
                        ef_res = str(_confine_path(ef, for_write=True))
                    elif default_f:
                        ef_res = default_f
                    else:
                        return "batch edit missing `file` (and no default file given)", True
                    ce = dict(ed)
                    ce["file"] = ef_res
                    clean_edits.append(ce)
                with tempfile.NamedTemporaryFile("w", suffix=".json", delete=False, encoding="utf-8") as tf:
                    json.dump({"edits": clean_edits}, tf)
                    tpath = tf.name
                try:
                    cli = ["patch"]
                    if default_f:
                        cli.append(default_f)
                    cli.extend(["--batch", tpath, "--root", str(WORK_ROOT)])
                    if entry_confined:
                        cli.extend(["--entry", entry_confined])
                    if args.get("allow_fewer_tests"):
                        cli.append("--allow-fewer-tests")
                    if args.get("allow_slow"):
                        cli.append("--allow-slow")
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
            f = str(_confine_path(args["file"], for_write=True))
            with tempfile.NamedTemporaryFile("w", suffix=".hua", delete=False, encoding="utf-8") as tf:
                tf.write(args["body"])
                tpath = tf.name
            try:
                cli = ["patch", f, target, "--body-file", tpath, "--root", str(WORK_ROOT)]
                if args.get("add"):
                    cli.append("--add")
                if entry_confined:
                    cli.extend(["--entry", entry_confined])
                if args.get("allow_fewer_tests"):
                    cli.append("--allow-fewer-tests")
                if args.get("allow_slow"):
                    cli.append("--allow-slow")
                if no_test:
                    cli.append("--no-test")
                rc, txt = runner(cli)
                return txt, rc != 0
            finally:
                try:
                    os.unlink(tpath)
                except OSError:
                    pass
    except (ValueError, KeyError) as exc:
        return str(exc), True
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
    global WORK_ROOT
    ap = argparse.ArgumentParser(description="Hooah 6-tool MCP stdio server")
    ap.add_argument("--root", default=os.environ.get("HUA_MCP_ROOT", ""), help="Confined workspace root directory")
    ns, _ = ap.parse_known_args()
    WORK_ROOT = Path(ns.root).resolve() if ns.root else Path.cwd().resolve()

    for raw in sys.stdin:
        raw = raw.strip()
        if not raw:
            continue
        try:
            req = json.loads(raw)
        except json.JSONDecodeError as exc:
            _reply(None, error={"code": -32700, "message": f"Parse error: {exc}"})
            continue
        if not isinstance(req, dict):
            _reply(None, error={"code": -32600, "message": "Invalid Request: expected JSON object"})
            continue
        req_id = req.get("id")
        method = req.get("method", "")
        params = req.get("params") or {}
        if method == "initialize":
            _reply(req_id, {
                "protocolVersion": "2024-11-05",
                "capabilities": {"tools": {}},
                "serverInfo": {"name": "hua-mcp", "version": "0.3.0"},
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
