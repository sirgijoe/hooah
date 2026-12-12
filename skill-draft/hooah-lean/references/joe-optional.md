# Joe-specific steps (optional; each has a no-Joe fallback)

Skip this file if Joe is not installed.

| With Joe | Without Joe |
|---|---|
| `fm <topic>` returns only the matching FM entry | Search FM.md for the heading, read ~20 lines |
| `sigs <file\|module>` returns signatures only | Search the file for `^rule `/`^data `/`^choice ` lines |
| `joe_shrink` / `joe_summarize` on big files or logs | Search, or read the tail |
| `joe_run_command` runs tests; read the summary only | Run `hua test` / the manifest script yourself |
| Queue a Joe mission for jobs over 40 lines or many files | Write it yourself |

Small jobs (up to 40 lines of `.hua`, one file): write them yourself.

## Joe mission for Hooah work
Every Hooah mission must include FM.md or Joe's output is garbage (even tests fail). Reuse the existing setup; do not invent a new one.

Structure: FM, then BAR, then WORK, then AAR, then the finished product.
- FM: give Joe the file path of `docs\FM.md`. Pass the path only; do not paste or read it yourself.
- BAR: goal, target file, the exact `hua.cmd test <file>` pass/fail line, out-of-scope.
- WORK: Joe writes the `.hua` with `>>` tests and runs them.
- AAR: Joe reports pass/fail as the summary line only.
- Finished product: the `.hua` in place, tests passing.
- Model: 9b or 4b, never 35b. Two failed attempts: Joe stops and reports.
- Include `sigs` output for modules it must call, not whole files.
- Queue with `joe_queue_mission`; check with `joe_check_mission`; read only the AAR.

## Project rules
- No `Co-Authored-By` or noreply trailers on commits.
- One Opus review; Fable only once, at the end.
