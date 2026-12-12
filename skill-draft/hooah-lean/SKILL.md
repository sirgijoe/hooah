---
name: hooah-work
description: "Use when writing, fixing, building or testing Hooah: .hua files, the hua compiler, FM.md, or a Joe mission that writes Hooah. Not for other Joe app work."
---

# Hooah work

Hooah compiles to C11 and is strict; guessing its syntax from Python or Rust fails. Work from the Hooah repo root.

## Never read whole files
Do not read all of `docs/FM.md` or whole source files. Read signatures plus the one FM entry you need.
- FM entry: search `docs/FM.md` for one heading or method (`when`, `.pad_start`, `json.parse`), then read about 20 lines around the hit.
- Signatures: search the file for `^rule `, `^data `, `^choice ` lines; read a body only for the rule you change.
- Other docs: search, read only matching lines. Big logs: search or read the tail.

## Write
Look up each construct you are unsure of before writing. Put `>>` examples above rules; they are the tests. Common traps: `references/syntax-traps.md` (optional).

## Test
- One file: `hua test <file>` (Windows: `hua.cmd test <file>`). Check only: `hua check <file>`. Build: `hua build <file> -OutExe <exe>`.
- Compiler suite: `powershell -NoProfile -ExecutionPolicy Bypass -File tools\run_manifest.ps1` (Linux: `tools/run_manifest.sh`).
- Read only the summary line (`run_manifest: N fixtures, M failed`) and lines starting `FAIL`.

## Rules
- Two failed attempts on one job: stop and report.
- Do not commit or push unless asked.
- One review pass; no review loops.
- Compiler or runtime change: `references/compiler-work.md`.
- Suspected compiler bug: `references/open-bugs.md` first.
- New bug: write a minimal repro `.hua` and propose it for `docs/KNOWN-BUGS.md`; do not edit that file.

## Joe (optional)
Only if the Joe app is available: `references/joe-optional.md` (lookup tools, missions, small-model rules, commit-trailer rule). Everything above works without it.
