#!/usr/bin/env python3
"""Confined, timeout-guarded 12-tool MCP stdio server for Hooah (argument names: file, name, entry, body):
hua_outline, hua_context, hua_impact, hua_fm, hua_patch, hua_test,
hua_rename, hua_search, hua_deps, hua_slice, hua_status, hua_new.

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

SUPPORTED_PROTOCOLS = ["2024-11-05", "2025-03-26", "2025-06-18"]   # oldest to newest
BIN_TIMEOUT_SEC = 20
DRIVER_TIMEOUT_SEC = 60
WORK_ROOT = Path.cwd().resolve()
ALLOW_SELF_PATCH = False


def _is_within(child: Path, parent: Path) -> bool:
    try:
        child.relative_to(parent)
        return True
    except ValueError:
        return False


def _confine_path(raw_path: str, for_write: bool = False, base_dir: Path = None) -> Path:
    if not raw_path or not isinstance(raw_path, str):
        raise ValueError("path is required")
    p = Path(raw_path)
    if not p.is_absolute():
        if base_dir is not None:
            cand = base_dir / p
            if cand.exists() or not (WORK_ROOT / p).exists():
                p = cand
            else:
                p = WORK_ROOT / p
        else:
            p = WORK_ROOT / p
    resolved = p.resolve()
    if not _is_within(resolved, WORK_ROOT):
        raise ValueError(f"path refused: `{raw_path}` resolves outside workspace root `{WORK_ROOT}`")
    if for_write and not ALLOW_SELF_PATCH:
        if _is_within(resolved, COMPILER_SRC) or _is_within(resolved, PLUGINS_DIR):
            raise ValueError(f"write refused: `{raw_path}` targets compiler/plugin sources (pass --allow-self-patch to permit)")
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
        "description": "Compact outline (signatures and line numbers) of a .hua file or whole project (--project), omitting >> tests by default.",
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
        "description": "One-shot rule/type context (uses, exact source span, referenced types/consts, callees/callers, === tests ===, slim FM + plugin docs) or whole small project (`project: true`, raw source under 4 KB else outline).",
        "inputSchema": {
            "type": "object",
            "properties": {
                "file": {"type": "string", "description": "Path to .hua file inside workspace root (entry file when `project: true`)"},
                "name": {"type": "string", "description": "Rule name (or type name if is_type=true); omit when `project: true`"},
                "project": {"type": "boolean", "default": False, "description": "Whole project in one call: raw source under 4 KB, else outline"},
                "is_type": {"type": "boolean", "default": False},
                "no_core": {"type": "boolean", "default": True},
                "entry": {"type": "string", "description": "Optional entry .hua file to resolve cross-module callers"},
            },
            "required": ["file"],
        },
    },
    {
        "name": "hua_impact",
        "description": "List every definition and cross-module reference site of a rule, data, choice, variant, or const.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "entry": {"type": "string", "description": "Entry .hua file inside workspace root"},
                "name": {"type": "string", "description": "Symbol or mod.symbol (deprecated alias: symbol)"},
            },
            "required": ["entry", "name"],
        },
    },
    {
        "name": "hua_fm",
        "description": "Fetch concise Hooah Field Manual: brief core (--brief), topic list with sizes (`list: true`), cold-start topics (e.g. 'fs,json,http'), or per-file brief chunks.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "brief": {"type": "boolean", "default": True, "description": "Core brief. With `topics` the output always starts with the core brief, so `brief: false` together with `topics` is an error"},
                "list": {"type": "boolean", "default": False, "description": "List every valid topic name with its byte size (`hua fm --list`)"},
                "topics": {"type": "string", "description": "Comma-separated topic names (e.g. 'fs,json,flags'); not together with `file`"},
                "for": {"type": "string", "description": "Task description words (`fm --for \"words\"`) to select relevant topics; not together with `topics` or `file`"},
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
                "name": {"type": "string", "description": "Target name for a single edit: a rule, data, choice, const, 'use', or `tests:<rule>` (replace every >> line of that rule, anywhere in the file). Deprecated aliases: rule_name, target"},
                "body": {"type": "string", "description": "Complete item text (with optional // comment and >> tests); for `tests:<rule>` only the >> lines. Not needed with remove"},
                "remove": {"type": "boolean", "default": False, "description": "Delete the rule/data/choice/const `name`; with `tests:<rule>` delete that rule's >> tests only"},
                "edits": {
                    "type": "array",
                    "description": "Atomic batch of edits: [{file?, name, body?, add?, remove?}] applied & checked together (relative `file` paths resolve against the entry's folder; `target` is a deprecated alias of `name`)",
                    "items": {
                        "type": "object",
                        "properties": {
                            "file": {"type": "string"},
                            "name": {"type": "string"},
                            "body": {"type": "string"},
                            "add": {"type": "boolean"},
                            "remove": {"type": "boolean"},
                        },
                        "required": ["name"],
                    },
                },
                "add": {"type": "boolean", "default": False},
                "allow_fewer_tests": {"type": "boolean", "default": False},
                "allow_slow": {"type": "boolean", "default": False, "description": "Fuzz: a rule that only hits the step limit through slow recursion (naive fib) is a WARN, not a FAIL; real loops still fail"},
                "no_test": {"type": "boolean", "default": False},
                "no_fuzz": {"type": "boolean", "default": False, "description": "Skip boundary fuzzing and the differential diff; >> tests still run"},
                "strict": {"type": "boolean", "default": False, "description": "Boundary-fuzz faults and checker warnings FAIL the patch (default: fuzz faults are WARN; a loop that never ends always fails)"},
                "verbose": {"type": "boolean", "default": False, "description": "Print a PASS line per example (--verbose)"},
                "entry": {"type": "string", "description": "Optional entry .hua file to check/test the whole bundle (without it, files that use the patched name are checked too)"},
                "delete": {"type": "string", "description": "Delete the rule named here from `file` (`patch <file> --delete <rule>`); runs no tests; not with `name`, `body`, `edits`"},
                "line": {
                    "type": "object",
                    "description": "Replace one line of rule `name` in `file` (`patch <file> <rule> --line old new`); not with `body`, `edits`, `remove`",
                    "properties": {"old": {"type": "string"}, "new": {"type": "string"}},
                    "required": ["old", "new"],
                },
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
                "verbose": {"type": "boolean", "default": False, "description": "Print a PASS line per example (-v)"},
                "folder": {"type": "string", "description": "Folder inside workspace root: run every .hua file's examples (`test <folder>`); instead of `file`"},
                "recursive": {"type": "boolean", "default": False, "description": "With `folder`: also run subfolders (`--recursive`)"},
            },
        },
    },
    {
        "name": "hua_rename",
        "description": "Rename a rule, data, choice, or const project-wide (`rename <file> <old> <new>`): the definition and every reference.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "file": {"type": "string", "description": "Path to .hua file inside workspace root that defines the symbol"},
                "old": {"type": "string", "description": "Current name"},
                "new": {"type": "string", "description": "New name"},
            },
            "required": ["file", "old", "new"],
        },
    },
    {
        "name": "hua_search",
        "description": "Find a word across the .hua files of a folder (`search <word> [folder]`).",
        "inputSchema": {
            "type": "object",
            "properties": {
                "word": {"type": "string", "description": "Word to find"},
                "folder": {"type": "string", "description": "Folder inside workspace root (default: workspace root)"},
            },
            "required": ["word"],
        },
    },
    {
        "name": "hua_deps",
        "description": "List the modules a .hua file uses and the modules that use it (`deps <file>`).",
        "inputSchema": {
            "type": "object",
            "properties": {"file": {"type": "string", "description": "Path to .hua file inside workspace root"}},
            "required": ["file"],
        },
    },
    {
        "name": "hua_slice",
        "description": "Print only the named rules (with their >> tests) of a .hua file (`slice <file> <rule>...`).",
        "inputSchema": {
            "type": "object",
            "properties": {
                "file": {"type": "string", "description": "Path to .hua file inside workspace root"},
                "rules": {"type": "array", "items": {"type": "string"}, "description": "Rule names to print (at least one)"},
            },
            "required": ["file", "rules"],
        },
    },
    {
        "name": "hua_status",
        "description": "One-glance project summary: files, rules, examples, entry, and test result (`status [folder]`).",
        "inputSchema": {
            "type": "object",
            "properties": {
                "folder": {"type": "string", "description": "Folder inside workspace root (default: workspace root)"},
                "recursive": {"type": "boolean", "default": False, "description": "Also scan subfolders (`--recursive`)"},
            },
        },
    },
    {
        "name": "hua_check",
        "description": "Type-check a .hua file and its >> examples without running them (`check <file>`).",
        "inputSchema": {
            "type": "object",
            "properties": {
                "file": {"type": "string", "description": "Path to .hua file inside workspace root"},
                "strict": {"type": "boolean", "default": False, "description": "Treat checker warnings as errors (exit non-zero)"},
                "timings": {"type": "boolean", "default": False, "description": "Include compiler phase timings"},
            },
            "required": ["file"],
        },
    },
    {
        "name": "hua_diagnose",
        "description": "Run >> examples and group failures by rule, likeliest culprit first (`diagnose <file>`).",
        "inputSchema": {
            "type": "object",
            "properties": {
                "file": {"type": "string", "description": "Path to .hua file inside workspace root"},
                "rule": {"type": "string", "description": "Focus on one failing rule (`--rule <name>`)"},
                "all": {"type": "boolean", "default": False, "description": "Lift output size cap (`--all`)"},
            },
            "required": ["file"],
        },
    },
    {
        "name": "hua_new",
        "description": "Scaffold a new project (`new <name> [folder]`): a starter .hua file that passes its own test.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "name": {"type": "string", "description": "Project name"},
                "folder": {"type": "string", "description": "Folder inside workspace root to create it in (default: workspace root)"},
            },
            "required": ["name"],
        },
    },
]


def _alias(args, canonical, old_keys, notes):
    """The value of `canonical`, or of a deprecated alias (with a note)."""
    if args.get(canonical) not in (None, ""):
        return args[canonical]
    for k in old_keys:
        if args.get(k) not in (None, ""):
            notes.append(f"`{k}` is deprecated, use `{canonical}`")
            return args[k]
    return None


def _call_tool(name, args, notes=None):
    if notes is None:
        notes = []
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
            if args.get("project"):
                if args.get("name"):
                    return "hua_context: omit `name` when `project: true`", True
                rc, txt = _run_bin(["context", "--project", f])
                return txt, rc != 0
            if not args.get("name"):
                return "hua_context requires `file` and `name` (or `project: true`)", True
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
            sym = _alias(args, "name", ["symbol"], notes)
            if not sym:
                return "hua_impact requires `entry` and `name`", True
            rc, txt = _run_bin(["impact", ent, sym])
            return txt, rc != 0
        if name == "hua_fm":
            cli = ["fm"]
            if args.get("list"):
                if args.get("file") or args.get("topics") or args.get("for"):
                    return "hua_fm: `list: true` cannot be combined with `file`, `topics`, or `for`", True
                rc, txt = _run_bin(["fm", "--list"])
                return txt, rc != 0
            if sum(bool(args.get(k)) for k in ("topics", "file", "for")) > 1:
                return "hua_fm: pass at most one of `file`, `topics`, or `for`", True
            if args.get("topics") and args.get("brief") is False:
                return "hua_fm: `brief: false` conflicts with `topics` (topic output always starts with the core brief); drop one of them", True
            if args.get("file"):
                cli.append(str(_confine_path(args["file"])))
                if args.get("brief", True):
                    cli.append("--brief")
            elif args.get("for"):
                cli.extend(["--for", str(args["for"])])
            elif args.get("topics"):
                cli.extend(["--topic", args["topics"], "--with-core"])  # the tool keeps the core brief first
            else:
                cli.append("--brief")
            rc, txt = _run_bin(cli)
            return txt, rc != 0
        if name == "hua_rename":
            f = str(_confine_path(args["file"], for_write=True))
            if not args.get("old") or not args.get("new"):
                return "hua_rename requires `file`, `old` and `new`", True
            rc, txt = _run_bin(["rename", f, args["old"], args["new"]])
            return txt, rc != 0
        if name == "hua_search":
            if not args.get("word"):
                return "hua_search requires `word`", True
            cli = ["search", args["word"]]
            if args.get("folder"):
                cli.append(str(_confine_path(args["folder"])))
            rc, txt = _run_bin(cli)
            return txt, rc != 0
        if name == "hua_deps":
            rc, txt = _run_bin(["deps", str(_confine_path(args["file"]))])
            return txt, rc != 0
        if name == "hua_slice":
            f = str(_confine_path(args["file"]))
            rules = args.get("rules")
            if not isinstance(rules, list) or not rules or not all(isinstance(r, str) and r for r in rules):
                return "hua_slice requires `file` and `rules` (a non-empty list of rule names)", True
            rc, txt = _run_bin(["slice", f] + rules)
            return txt, rc != 0
        if name == "hua_status":
            cli = ["status"]
            if args.get("folder"):
                cli.append(str(_confine_path(args["folder"])))
            if args.get("recursive"):
                cli.append("--recursive")
            rc, txt = _run_driver(cli)
            return txt, rc != 0
        if name == "hua_check":
            f = str(_confine_path(args["file"]))
            cli = ["check", f]
            if args.get("strict"):
                cli.append("--strict")
            if args.get("timings"):
                cli.append("--timings")
            rc, txt = _run_driver(cli)
            return txt, rc != 0
        if name == "hua_diagnose":
            f = str(_confine_path(args["file"]))
            cli = ["diagnose", f]
            if args.get("rule"):
                cli.extend(["--rule", str(args["rule"])])
            if args.get("all"):
                cli.append("--all")
            rc, txt = _run_driver(cli)
            return txt, rc != 0
        if name == "hua_new":
            if not args.get("name"):
                return "hua_new requires `name`", True
            cli = ["new", args["name"]]
            if args.get("folder"):
                cli.append(str(_confine_path(args["folder"], for_write=True)))
            rc, txt = _run_bin(cli)
            return txt, rc != 0
        if name == "hua_test":
            if args.get("folder"):
                if args.get("file") or args.get("fuzz"):
                    return "hua_test: `folder` cannot be combined with `file` or `fuzz`", True
                cli = ["test", str(_confine_path(args["folder"]))]
                if args.get("recursive"):
                    cli.append("--recursive")
                if args.get("verbose"):
                    cli.append("-v")
                rc, txt = _run_driver(cli)
                return txt, rc != 0
            if not args.get("file"):
                return "hua_test requires `file` (or `folder`)", True
            f = str(_confine_path(args["file"]))
            cli = ["test"]
            if args.get("fuzz"):
                cli.append("--fuzz")
            cli.append(f)
            if args.get("verbose"):
                cli.append("-v")
            if args.get("allow_slow"):
                cli.append("--allow-slow")
            rc, txt = _run_driver(cli)
            return txt, rc != 0
        if name == "hua_patch":
            no_test = bool(args.get("no_test"))
            runner = _run_bin if no_test else _run_driver
            if args.get("delete") not in (None, ""):
                if args.get("edits") is not None or args.get("body") is not None or args.get("name") or args.get("line") or args.get("add") or args.get("remove"):
                    return "hua_patch: `delete` cannot be combined with `name`, `body`, `edits`, `line`, `add` or `remove`", True
                if not args.get("file"):
                    return "hua_patch `delete` requires `file`", True
                f = str(_confine_path(args["file"], for_write=True))
                rc, txt = _run_driver(["patch", f, "--delete", str(args["delete"]), "--root", str(WORK_ROOT)])
                return txt, rc != 0
            line = args.get("line")
            if line is not None:
                if not isinstance(line, dict) or not isinstance(line.get("old"), str) or not isinstance(line.get("new"), str) or not line["old"]:
                    return "hua_patch `line` must be an object with string `old` and `new`", True
                lt = _alias(args, "name", ["target", "rule_name"], notes)
                if not args.get("file") or not lt:
                    return "hua_patch `line` requires `file` and `name`", True
                if args.get("edits") is not None or args.get("body") is not None or args.get("remove") or args.get("add"):
                    return "hua_patch: `line` cannot be combined with `body`, `edits`, `add` or `remove`", True
                f = str(_confine_path(args["file"], for_write=True))
                cli = ["patch", f, lt, "--line", line["old"], line["new"], "--root", str(WORK_ROOT)]
                if args.get("strict"):
                    cli.append("--strict")
                if args.get("no_fuzz"):
                    cli.append("--no-fuzz")
                if args.get("allow_slow"):
                    cli.append("--allow-slow")
                if no_test:
                    cli.append("--no-test")
                if args.get("verbose"):
                    cli.append("--verbose")
                rc, txt = runner(cli)
                return txt, rc != 0
            entry_confined = str(_confine_path(args["entry"])) if args.get("entry") else None
            if "edits" in args and args["edits"] is not None:
                edits_in = args["edits"]
                if not isinstance(edits_in, list) or len(edits_in) == 0:
                    return "`edits` must be a non-empty list of objects", True
                default_f = str(_confine_path(args["file"], for_write=True)) if args.get("file") else None
                batch_base = Path(entry_confined).parent if entry_confined else (Path(default_f).parent if default_f else WORK_ROOT)
                clean_edits = []
                for ed in edits_in:
                    if not isinstance(ed, dict):
                        return "each item in `edits` must be an object with string `name` and `body` (`body` is optional with `remove`)", True
                    ed = dict(ed)
                    en = _alias(ed, "name", ["target"], notes)
                    ed.pop("name", None)
                    if not isinstance(en, str) or not en:
                        return "each item in `edits` must be an object with string `name` and `body` (`body` is optional with `remove`)", True
                    ed["target"] = en
                    if ed.get("remove"):
                        ed.setdefault("body", "")
                    if not isinstance(ed.get("body"), str):
                        return "each item in `edits` must be an object with string `name` and `body` (`body` is optional with `remove`)", True
                    ef = ed.get("file")
                    if ef:
                        ef_res = str(_confine_path(ef, for_write=True, base_dir=batch_base))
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
                    if args.get("strict"):
                        cli.append("--strict")
                    if args.get("no_fuzz"):
                        cli.append("--no-fuzz")
                    if no_test:
                        cli.append("--no-test")
                    if args.get("verbose"):
                        cli.append("--verbose")
                    rc, txt = runner(cli)
                    return txt, rc != 0
                finally:
                    try:
                        os.unlink(tpath)
                    except OSError:
                        pass
            target = _alias(args, "name", ["target", "rule_name"], notes)
            if not args.get("file") or not target or ("body" not in args and not args.get("remove")):
                return "hua_patch requires either `edits` or (`file`, `name`, `body`; `body` is optional with `remove`)", True
            f = str(_confine_path(args["file"], for_write=True))
            with tempfile.NamedTemporaryFile("w", suffix=".hua", delete=False, encoding="utf-8") as tf:
                tf.write(args.get("body") or "")
                tpath = tf.name
            try:
                cli = ["patch", f, target, "--body-file", tpath, "--root", str(WORK_ROOT)]
                if args.get("add"):
                    cli.append("--add")
                if args.get("remove"):
                    cli.append("--remove")
                if args.get("strict"):
                    cli.append("--strict")
                if args.get("no_fuzz"):
                    cli.append("--no-fuzz")
                if entry_confined:
                    cli.extend(["--entry", entry_confined])
                if args.get("allow_fewer_tests"):
                    cli.append("--allow-fewer-tests")
                if args.get("allow_slow"):
                    cli.append("--allow-slow")
                if no_test:
                    cli.append("--no-test")
                if args.get("verbose"):
                    cli.append("--verbose")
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


def _negotiate(requested):
    """Echo the client's protocol version when supported, else the newest supported one."""
    if isinstance(requested, str) and requested in SUPPORTED_PROTOCOLS:
        return requested
    return SUPPORTED_PROTOCOLS[-1]


def _reply(req_id, result=None, error=None):
    msg = {"jsonrpc": "2.0", "id": req_id}
    if error is not None:
        msg["error"] = error
    else:
        msg["result"] = result
    sys.stdout.write(json.dumps(msg) + "\n")
    sys.stdout.flush()


def main():
    global WORK_ROOT, ALLOW_SELF_PATCH
    ap = argparse.ArgumentParser(description="Hooah 12-tool MCP stdio server")
    ap.add_argument("--root", default=os.environ.get("HUA_MCP_ROOT", ""), help="Confined workspace root directory")
    ap.add_argument("--allow-self-patch", action="store_true", help="Allow writes into compiler/src and plugins directories")
    ns, _ = ap.parse_known_args()
    WORK_ROOT = Path(ns.root).resolve() if ns.root else Path.cwd().resolve()
    ALLOW_SELF_PATCH = bool(ns.allow_self_patch)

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
                "protocolVersion": _negotiate(params.get("protocolVersion")),
                "capabilities": {"tools": {}},
                "serverInfo": {"name": "hua-mcp", "version": "0.3.0"},
            })
        elif method == "notifications/initialized":
            continue
        elif method == "tools/list":
            _reply(req_id, {"tools": TOOLS})
        elif method == "tools/call":
            notes = []
            txt, is_err = _call_tool(params.get("name", ""), params.get("arguments") or {}, notes)
            res = {"content": [{"type": "text", "text": txt}], "isError": is_err}
            if notes:
                res["deprecated"] = notes
                res["content"][0]["text"] = txt + "\n" + "\n".join(f"deprecated: {x}" for x in notes)
            _reply(req_id, res)
        elif req_id is not None:
            _reply(req_id, error={"code": -32601, "message": f"Method not found: {method}"})


if __name__ == "__main__":
    main()
