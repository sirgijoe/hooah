# Design: module roots (folders in a Hooah project)

Status: DESIGN ONLY, nothing built. Revision 2, 2026-12-19, against HEAD cf2b443 (line numbers are from that commit).
Problem: a shared module (`src/pf.hua`) cannot be used from category subfolders (`src/fishing/plan.hua`), and `hua test <folder>` does not enter subfolders. Today's workaround is copying every source into one flat temporary folder.

## Review changes (revision 2)
1. **Reserved names split (was wrong).** Revision 1 applied `_reserved_name` (`main.hua:89`) to source modules; that list holds `ast, parser, checker, codegen, devtools, main`, which the compiler itself uses, so it would have broken self-hosting. The list is now a plugin-naming rule only, as it is today. Source modules get their own short list (2.3).
2. **Aliases are in version 1.** `use fishing.setup as fishing_setup`. Three `setup.hua` files in one program is the normal shape of a category library, so "rename the file" is not an answer. The cheap form is chosen: the alias is the module's one name for the whole program (every importer of that file writes the same name). That costs parser and loader work only; checker, codegen, C names, units and cache stay untouched. A different alias per importing file is deferred (step 11) because it needs the checker to canonicalize type texts.
3. **Shadow rule added.** A bare `use pf` that resolves from a marked root while another `pf.hua` sits beside the importing file is now an error naming both files (2.2). Same for a `plugins/` folder or `TRUSTED.json` below the root (2.4). Revision 1's claim that a stray marker "never picks a wrong file" was false for exactly this case.
4. **Folder-test dedupe narrowed.** An imported module's examples are skipped only when that module is itself in the list of files being tested (so it runs once, under its own name). A module outside the list keeps running with its importer. The guarantee is written down (2.7) and has fixtures. `hua test file.hua` is unchanged.
5. **FM core line: amend recommended.** Correctness over byte count; exact wording and measured cost in 2.9, with the keep-identical option beside it for Joseph's decision.
6. The verified silent truncation (`use fishing.plan` loads `fishing.hua`) is now the first failing-first test of the plan.

## 1. What happens today

| What | Where | Behavior |
|---|---|---|
| Parse `use` | `parser.hua:1637-1648` | Takes one IDENT, then `_skip_line`. `use fishing.plan` is silently read as `use fishing` (verified: with `fishing.hua` returning 11 and `fishing/plan.hua` returning 22, `fishing.tag() == 11` passes). `use ../pf` gives "expected module name after `use`". Result is `ProgramAst.uses [Text]`. |
| Load | `main.hua:669 _load_module`, `:611 _resolve_dep`, `:2730 _load_program` | The entry is module `entry`. Each non-std `use dep` reads `{dep}.hua` through `files.read_only(base_dir)`, `base_dir = path.parent(in_path)`. That capability cannot see above the entry's folder. |
| base_dir computed | `main.hua:920, 1703, 1789, 2264, 2402, 2951, 3344` | Seven copies of `path.parent(entry)`; more places rebuild a module's file as `path.join(base_dir, f"{lm.name}.hua")` (`:1547, 1820, 2279, 2411, 3359`, `devtools.hua:584 _where`). |
| Std names | `checker.hua:636 is_std_mod` | `use json` never touches the disk. A `json.hua` beside the entry is ignored without a word. |
| Plugins | `main.hua:641-665` | `plugins/<dep>/plugin.json` under base_dir, or the shipped root. File + plugin of one name is an error; project + shipped plugin of one name too. `_reserved_name` (`:89`) limits what a *plugin* may be called. |
| Missing module | `main.hua:73 _read_fail` | "no module `pf`: there is no pf.hua beside the entry file and no plugin named `pf` (plugins/pf/plugin.json)". |
| Module identity | checker `env.uses`, `codegen.hua:113 _cm` | One identifier everywhere: `pf.rule()`, type text `pf.Item`, C names `m2_pf_rule_x`, one split unit per module. |
| Tools | `impact.hua:398 load_project`, `:146 _walk`, `:298 _resolve_use` | `impact`, `context`, `rename`, `diagnose` and patch's `users:` line resolve a `use` as "same folder, then each folder above": a second resolver that disagrees with the compiler. |
| `hua test <folder>` | `hua.sh:54-74`, `hua.ps1:117-` | Shell loop over `"$D"/*.hua` with `>>` lines, one `hua test` per file, no subfolders; order from the shell glob. `hua test file.hua` runs the entry's examples and every used module's (verified: "2 examples: 1 passed, 1 failed" with the failure in the imported file). |
| Docs | `FM.md:50` (core brief), `:98-100` (chunk `use`), `:78` | "`use util` loads util.hua beside the entry". Golden: `compiler/tests/fm_loader/brief.golden` (130,060 B; the core line appears in it 47 times). |

## 2. The design

One sentence: **`use a.b` is the file `a/b.hua` under the module root; the root is the nearest folder at or above the entry file that holds `hua.toml` (the entry's own folder when there is none); the module is called by its last name, `b.rule()`, or by the name after `as`.**

### 2.1 Module root
- Start at the entry file's folder (absolute, from its real path, so the answer never depends on the folder the command runs in). Look for a file named exactly `hua.toml` there, then in each parent up to the drive or file-system root. The first one found marks the root.
- None found: root = the entry's folder. Every standalone program, existing fixture, plugin test and the compiler's own sources behave exactly as today.
- `hua.toml` version 1 is a marker: empty, or blank lines and `#` comments. Anything else is an error ("hua.toml: settings are not supported yet; leave the file empty (it only marks the module root)"). The compiler cannot `use` the toml plugin, and ignoring `root = "src"` silently would mislead.
- For Hooah Prompt the marker goes inside `src/`, next to `pf.hua`.
- `hua status` prints one line `module root: <dir> (hua.toml)` or `module root: <dir> (entry folder, no hua.toml)`.

### 2.2 Resolution: root only, and never a silent choice
- `use pf` -> `<root>/pf.hua`. `use fishing.plan` -> `<root>/fishing/plan.hua`. Segments are identifiers (ASCII letters, digits, `_`), joined by dots; no `..`, no `/`, no quotes, no extension.
- A file addresses its sibling like everyone else: `src/fishing/plan.hua` writes `use fishing.bait`.
- Why root only: a `use` line means the same file wherever it is written, one grep finds every user, and there is no search order.
- **Shadow rule (error).** For a bare `use x` written in a file whose folder is not the root: if `x.hua` exists beside that file, compilation stops, whether or not `<root>/x.hua` exists.
  - Both exist: "`use pf` means Desktop/pf.hua (module root Desktop, marked by Desktop/hua.toml), but Hooah Prompt/src/pf.hua sits beside this file. If Hooah Prompt/src is its own project, put an empty hua.toml in it." When every folder name on the way down is a valid segment (`fishing/pf.hua`), the message adds: "to use the nearby file write `use fishing.pf`". A folder such as `Hooah Prompt` (space) cannot appear in a `use`, so only the marker fix is offered there.
  - Only the sibling exists: the "write `use fishing.bait`" message (2.6 #3).
  - Consequence: a root `pf.hua` and a `fishing/pf.hua` cannot both exist if a file in `fishing/` writes bare `use pf`. That is intended; rename one.
- This catches the forgotten-marker case (Desktop marker + Desktop/pf.hua + unmarked project with its own pf.hua). What it cannot catch: a stray marker above a project whose folder has no same-named file. Then the root's file is used, and the only signals are the `module root:` line of `hua status` and the root path printed in every module error.

### 2.3 Module names and aliases
- Default name = last segment: `use fishing.plan` gives `plan.make_trip(...)`, `plan.Trip`.
- Alias: `use fishing.setup as fishing_setup` gives `fishing_setup.run()`. `as` is read only in this position; it does not become a keyword (the lexer's list at `lexer.hua:35` is unchanged), so a variable named `as` keeps working.
- **One file, one name, per program.** The name (last segment or alias) is the module's identity for the whole program, exactly like today's single identifier. The loader keeps name -> root-relative path and the reverse and reports:
  - one name, two files: "two modules are named `setup` (fishing/setup.hua and automotive/setup.hua); give each its own name: `use fishing.setup as fishing_setup` and `use automotive.setup as automotive_setup`" (the suggested alias is the path with `_`);
  - one file, two names: "fishing/setup.hua is used as `fishing_setup` (app.hua) and as `fs` (report.hua); use one name in every file: `use fishing.setup as fishing_setup`".
- Cost of this form: parser (`as IDENT`, new parallel list `ProgramAst.use_paths`; `uses` keeps holding the single local names), loader (the two maps). Checker (`env.uses`, 8 sites), codegen, C names (`m13_fishing_setup_rule_x`, unique because names are unique), split units and the unit cache (keyed by the unit's text, which contains the name) need no change. impact.hua already keeps a per-file `aliases` map of local name -> file, so the tools fit.
- Cost of the full form (path = identity, any alias per file): type texts are compared as `mod.Type` strings in the checker, so every type text and every `mod.x` reference would have to be rewritten to a canonical name before comparison, and C names would need path mangling. Deferred to step 11; the version-1 form is a strict subset, so nothing written for v1 breaks later.
- What a **source module** name (last segment or alias) may not be:
  - a std module name (`checker.is_std_mod`) when reached by a dotted path or alias (bare `use json` is always the std module, unchanged);
  - `entry` (already reserved, `main.hua:688`);
  - the name of a plugin loaded in the same program (today's file-vs-plugin error, extended to dotted paths).
  Nothing else. `ast`, `parser`, `checker`, `codegen`, `devtools`, `main`, `lexer` stay legal source-module names. `_reserved_name` is not consulted for source modules.
- Bootstrap check: `compiler/src/main.hua` starts `use ast / parser / checker / codegen / devtools / impact`: bare names, flat folder, no marker, none of them std, plugin or `entry`. Every rule above leaves that build as it is.
- First segment may not be `plugins`. Dotted or aliased `use` inside a plugin's own files is an error (plugins stay flat and sealed).
- Leading `_` items stay private to their file. Folders add no privacy level.

### 2.4 Plugins and trust
- With a marker, project plugins and `plugins/TRUSTED.json` are read from `<root>/plugins/`. Without one this is the entry's folder, as today.
- Shadow rule for plugins (error): if the entry's folder, or any folder between it and the root, holds `plugins/<name>/plugin.json` for a name the program uses, or a `plugins/TRUSTED.json`: "plugins/sqlite beside fishing/plan.hua is not read; the module root is src (src/hua.toml), so plugins live in src/plugins. Move it there, or put an empty hua.toml in src/fishing if that folder is its own project." A trust file is never honored from anywhere but the root, and a stray one is reported, not ignored.

### 2.5 Paths on Windows, Linux, macOS
- Source text never holds a separator. The compiler joins with `/` and prints root-relative paths with `/`.
- Exact case everywhere: each segment is compared with the real name from `files.list` of its folder. `use Fishing.plan` with a folder `fishing` is an error on Windows and macOS too. Two entries in one folder differing only by case make any `use` of that name an error.
- Segments `con`, `prn`, `aux`, `nul`, `com1`-`com9`, `lpt1`-`lpt9` (any case) are refused everywhere.
- Identifiers are ASCII, so macOS Unicode normalization cannot bite. Folder links are not followed when walking.
- Root search and comparisons use the normalized real path (`_norm_path`, `_canon_path`, `main.hua:1450-1516`).

### 2.6 Error messages (each ends with the line to write)
1. Missing, no marker: today's text, byte for byte (fixture `plugins/unknown` expects it).
2. Missing under a marked root: "no module `bait`: there is no bait.hua in the module root src (marked by src/hua.toml) and no plugin named `bait`".
3. Same, with a sibling: "...; fishing/bait.hua exists beside this file: write `use fishing.bait`".
4. Same, found elsewhere under the root (bounded sorted walk): "...; did you mean `use automotive.bait`?" Two or more hits: list at most 3, pick none.
5. Shadow (2.2), plugin shadow and stray trust file (2.4).
6. Path forms (`use ../pf`, `use "fishing/plan.hua"`, `use fishing/plan`): "`use` takes a module name, not a file path: write `use pf` or `use fishing.plan` (folders under the module root, joined with dots)".
7. Trailing text: "unexpected `X` after `use fishing.plan`; write one module per line, optionally `as name`".
8. Case: "`use Fishing.plan`: the folder is named `fishing`; write `use fishing.plan`".
9. Same name twice / one file two names (2.3).
10. Name taken: "`use tools.json`: `json` is a standard module; write `use tools.json as tools_json`".

### 2.7 `hua test <folder>`
- Subfolders only with `--recursive` (`-r`). Default stays one folder (`hua test compiler/tests` must keep its meaning).
- Without the flag, when subfolders hold `.hua` files with `>>` lines: "note: 3 subfolders with examples were not tested; add --recursive".
- The list comes from the compiler: `bin/hua testlist <folder> [--recursive]` prints folder-relative paths with `/`, byte-sorted level by level, skipping dot folders, `node_modules`, `plugins`, folder links and `build` folders with no .hua file anywhere beneath them (generated output; a source category such as `src/build/` is walked, group 20, `impact.skip_folder`), keeping files with a `>>` line. `hua.sh` and `hua.ps1` loop over it.
- Each listed file is its own entry and finds its own root.
- **What a folder test guarantees:** every example that `hua test <file>` would run for each listed file is run at least once: the file's own examples and those of every source module it uses, directly or through other modules, wherever those modules live.
- **Dedupe, without losing coverage:** the wrapper hands the list to each run (`--listed <list file>`). In that run the loader drops the examples of a used module only if that module's file is in the list, because it runs as its own entry in the same folder test. A used module that is not in the list (outside the folder, or in a subfolder when `--recursive` is off) keeps its examples in every run that imports it. So listed files' examples run exactly once; unlisted imported modules run at least once, possibly more.
- `hua test file.hua` (no folder) is untouched: entry plus every used module, as FM.md:78 says.
- Summary and failures name files relative to the given folder. Exit 0 all pass, 1 any failure or no file with examples, 2 usage. `hua status` shares the code and the flag.

### 2.8 Other commands
- One helper replaces the seven `base_dir` copies: `_find_root(files, in_path, is_win) -> ModRoot(dir, entry_rel, marker)`. `_load_program` gets `files.read_only(root.dir)` and the entry as `entry_rel`.
- `LoadedModule` gains `file Text` (root-relative, "" for plugin and data modules); the `path.join(base_dir, f"{lm.name}.hua")` sites and `devtools._where` read it. That is what makes `patch`, `context --project`, `diagnose`, `rename`, `deps` right for subfolders and aliases.
- `impact.load_project` walks from the module root; `_resolve_use` is replaced by the loader's pure function (`impact.use_rel("fishing.plan") == "fishing/plan.hua"`). The search through parent folders is removed.
- `hua rename` rewrites `name.old` using each file's local name for the module. `hua new <name> [folder]` inside a marked root writes the dotted `use`.
- `hua build`: output name from the entry's stem; generated C is identical for any program without a marker.
- `HUA_PATCH_ROOT` / `patch --root` (write sandbox) are unrelated; docs always say "module root" for the new thing.

### 2.9 Effects
- Bootstrap: unchanged (2.3); stage2 == stage3 is the proof. Gate guard: fail if `hua.toml` exists in the repo root, `compiler/` or `compiler/src`.
- Test manifest: new `.hua` fixtures are listed in `compiler/tests/MANIFEST.txt` (`pass`, `reject <text>`, `support`). Marker files are not `.hua`.
- **FM core line (`FM.md:50`), needs Joseph's OK either way.** Today, 96 B: ``  - Multi-file: `use util` loads util.hua beside the entry; call `util.rule(...)`, `util.CONST`.``
  - Option A, amend (recommended), 154 B, +58: ``  - Multi-file: `use util` loads util.hua from the module root (entry folder unless `hua.toml` marks a folder above); call `util.rule(...)`, `util.CONST`.`` The core brief goes from 2,190 B to 2,248 B. `brief.golden` is regenerated with `brief_dump.sh`: 47 occurrences, +2,726 B (130,060 -> 132,786) from this line alone.
  - Option B, keep the line byte-identical: true for programs without a marker, incomplete inside a marked project; a model that only saw the brief would write `use bait` for a sibling and get the 2.6 #3 error with the fix. Costs nothing, relies on the error message.
  - Longer wording that also teaches the dotted form in core (225 B, +129) was measured and rejected: the dotted form belongs in the `use` chunk.
- Chunk `use` (`FM.md:99-100`), brief line and body line both gain one sentence (also changes the golden, 2 occurrences): "Folders: an empty `hua.toml` marks the module root; `use fishing.plan` loads `fishing/plan.hua` under it and is called `plan.rule(...)`; `use fishing.setup as fishing_setup` names it yourself (same name in every file); a bare `use pf` is `pf.hua` in the root, never the file's own folder." No new chunk.
- Also changes: one line in the `commands` chunk for `hua test <folder> --recursive`; `FM.md:78` gains "a folder test runs each listed file's examples once"; `hua help`; a "Modules and folders" paragraph in `compiler/SPEC.md`; README if it shows multi-file use. Re-run `tools/fm_audit`.
- Training: one import form, optional `as`, no relative paths, no search order, errors that print the fix. Worth landing before the freeze.

## 3. Rejected alternatives
- `use ../pf` / relative paths: meaning depends on where the file sits, breaks on every move, gives the module no clean name.
- Quoted paths: separator and case issues inside strings; a second way to say the same thing.
- Same-folder-first, or impact's walk through the parents: silent choice between two files.
- Search-path list (`hua.toml` or `HUA_PATH`): order- and machine-dependent.
- Root = the folder the command runs in; root by flag (`--root src`): cwd dependence, or a flag every agent call must repeat.
- No aliases, rename the files (revision 1): fails as soon as two categories each have a `setup.hua`.
- Per-file aliases with path identity in v1: right long-term shape, but needs type-text canonicalization across the checker and path mangling in codegen; too large to land safely before the freeze. Step 11.
- Calls by full path (`fishing.plan.rule()`): same checker cost, longer code at every call site.
- A warning instead of an error for the shadow rule: warnings scroll past agents; the wrong file would still compile.
- "Own examples only" in folder tests (revision 1): loses examples of imported modules outside the folder.
- Recursion by default in `hua test <folder>`: changes what existing commands test.
- Keeping the copy-to-flat-folder script: `patch`/`rename`/`impact` would edit copies; every model must be taught the workaround.
- `hua.toml` with real settings now: needs a TOML reader inside the compiler; nothing here needs a setting.

## 4. Build plan for the Opus builder (each step: failing test first, then the change, then full manifest + stage2 == stage3)

Fixtures live in `compiler/tests/modroot/`; shell checks in `compiler/tests/modroot/run.sh` with a `run.ps1` twin for the Windows items.

1. Strict `use` line (parser).
   - FIRST: `reject modroot/trunc/app.hua` (`use fishing.plan`, `>> probe() == 11`, calls `fishing.tag()`), `support modroot/trunc/fishing.hua` (tag returns 11), `support modroot/trunc/fishing/plan.hua` (tag returns 22). Passes today (the bug); must be rejected after (the module is now `plan`, so `fishing.tag()` is an unknown name; the builder puts the checker's real text in the manifest line). Twin `pass modroot/trunc/app_ok.hua`: `use fishing.plan`, `>> probe() == 22` via `plan.tag()` (passes once step 2 lands; list it then).
   - `reject modroot/parse/use_dotdot.hua`, `use_quoted.hua`, `use_slash.hua` -> "takes a module name, not a file path"
   - `reject modroot/parse/use_trailing.hua` (`use a b`) -> "one module per line"
   - `pass modroot/parse/as_variable.hua` (a variable named `as` still compiles)
   - Parser: `IDENT (. IDENT)* [as IDENT]`; `uses` = local name, new `ProgramAst.use_paths`. Run the whole manifest: any existing file with text after a `use` name surfaces here.
2. Root finder + loader; no change without a marker.
   - `pass modroot/flat/app.hua` + `support modroot/flat/util.hua` (no marker: standalone unchanged)
   - `pass modroot/selfnames/app.hua` + `support` files `parser.hua`, `checker.hua`, `ast.hua` in that folder (source modules may use the compiler's names; guards review point 1)
   - existing `reject compiler/tests/plugins/unknown/entry.hua` keeps its exact text
   - marker `modroot/proj/hua.toml`; `pass modroot/proj/fishing/plan.hua` (uses `pf`, `fishing.bait`), `pass modroot/proj/automotive/oil.hua` (uses `pf`), `pass modroot/proj/app.hua` (uses `fishing.plan`), `support modroot/proj/pf.hua`, `modroot/proj/fishing/bait.hua`
   - run.sh: `hua test proj/fishing/plan.hua` from three working folders gives identical output; C generated for `modroot/flat/app.hua` and for `compiler/src/main.hua` is byte-identical before and after this step (save the before files first).
   - Code: `_find_root`, `ModRoot`, `LoadedModule.file`, `_resolve_dep` dotted branch, replace the `base_dir` copies.
3. Aliases and name rules.
   - `pass modroot/alias/app.hua`: `use fishing.setup as fishing_setup`, `use automotive.setup as automotive_setup`, `use gardening.setup as gardening_setup` (three `support` files, marker `modroot/alias/hua.toml`); examples call all three.
   - `reject modroot/alias/dup.hua` (two `setup` without `as`) -> "give each its own name: `use fishing.setup as fishing_setup`"
   - `reject modroot/alias/two_names.hua` + `support modroot/alias/other.hua` (same file as `fs` and as `fishing_setup`) -> "use one name in every file"
   - `reject modroot/alias/std_name.hua` (`use tools.json`) -> "write `use tools.json as tools_json`"; `pass modroot/alias/std_alias.hua` (the fixed form)
   - `reject modroot/alias/as_entry.hua` (`... as entry`) -> "reserved"
   - run.sh: generated C of `alias/app.hua` holds `m13_fishing_setup_rule_` and no bare `m5_setup_rule_`.
4. Errors that name the fix.
   - `reject modroot/proj/fishing/bad_sibling.hua` (`use bait`) -> "write `use fishing.bait`"
   - `reject modroot/proj/bad_missing.hua` -> "in the module root"
   - `reject modroot/proj/bad_plugins.hua` (`use plugins.x`) -> "plugin"
   - `reject modroot/badtoml/app.hua` (marker holds `root = "src"`) -> "settings are not supported yet"
   - `reject modroot/proj/bad_device.hua` (`use fishing.nul`) -> "Windows"
5. Shadow rule (review point 3).
   - marker `modroot/shadow/hua.toml`, `support modroot/shadow/pf.hua` (returns 1), `support modroot/shadow/inner/src/pf.hua` (returns 2), `reject modroot/shadow/inner/src/library.hua` (`use pf`) -> "sits beside this file"
   - run.sh: in a temp copy, add an empty `inner/src/hua.toml`; `library.hua` now passes and gets 2.
   - run.sh: temp copy with `inner/src/plugins/demo/plugin.json` -> "plugins live in"; with `inner/src/plugins/TRUSTED.json` -> same error, and the native plugin it lists is not trusted.
6. Case rules.
   - `reject modroot/proj/bad_case.hua` (`use Fishing.plan`) -> "the folder is named `fishing`" (must fail on Windows, Linux, macOS alike: the Windows path-case test)
   - run.sh, Linux only: `Bait.hua` beside `bait.hua` in a temp copy -> "differ only by case"
   - run.ps1: entry passed as `...\PROJ\Fishing\plan.hua` (wrong case on the command line) still finds the root and passes.
7. Plugins under the root: `pass modroot/plug/sub/app.hua` with project plugin `modroot/plug/plugins/demo`; existing `compiler/tests/plugins/*` unchanged.
8. Tools follow the root and aliases. run.sh: `hua impact modroot/proj/app.hua double` lists `pf.hua` and `fishing/plan.hua`; `hua deps modroot/proj/fishing/plan.hua` names `pf` and `bait`; `hua rename` of a `pf` rule (temp copy) rewrites `fishing/plan.hua` and `automotive/oil.hua`; `hua rename` of a rule in `alias/fishing/setup.hua` rewrites `fishing_setup.old`; `hua patch` in `fishing/bait.hua` reports `users:` with `fishing/plan.hua`; `hua new gear fishing` writes `use fishing.gear`; `hua status modroot/proj` prints `module root:`. impact.hua `>>` examples for `use_rel`.
9. `hua test <folder> --recursive` (cases in `tools/test_hua_sh.sh`, temp copies of `modroot/proj`).
   - no flag: prints the note, counts only root files; `--recursive`: "N files pass" for all files with examples
   - inside, once: failing example in `fishing/bait.hua`, `hua test proj -r` exits 1 and shows that failure exactly once, under `fishing/bait.hua`
   - outside, still run: failing example in `pf.hua`, `hua test proj/fishing -r` exits 1 and shows the `pf` failure (pf is not in the list)
   - not listed, still run: failing example in `fishing/bait.hua`, `hua test proj` (no flag, `app.hua` uses it through `fishing.plan`) exits 1
   - single file unchanged: `hua test proj/app.hua` with a failing example in `pf.hua` prints "N examples: N-1 passed, 1 failed"
   - `hua testlist` output equals stored `modroot/proj.testlist` on Windows and Linux; empty folder exits 1
   - Code: `testlist`, `--listed`, both wrappers.
10. Docs per 2.9 (Option A or B as Joseph decides; with A regenerate `brief.golden` and state the new size in the commit), gate guard for a stray marker, full Windows run (`tools/run_manifest.ps1`), Linux gate, ASan/LSan.
11. Later, not in this build: per-file aliases with the root-relative path as identity (checker type-text canonicalization, path-mangled C names). Version-1 programs stay valid.

## 5. Risks and questions for Joseph (recommended answer first)

Risks
- A stray `hua.toml` above a project is caught by the shadow rule only when a same-named file or a `plugins` folder sits lower down. Otherwise the root's file is used; `hua status` and the root path in module errors are the only signals.
- Step 1 makes text after a `use` name an error; the step-1 manifest run shows how many existing files relied on it. Hooah Joe and the prompt library need one check each.
- The shadow rule forbids a root `pf.hua` plus a `fishing/pf.hua` when a file in `fishing/` writes bare `use pf`. Intended, but it is a new way to get an error.
- "Same alias in every file" needs discipline in a big project; the error prints the line to copy.
- `LoadedModule.file` and `ProgramAst.use_paths` change about 15 positional constructor calls; mechanical, needs the two-stage rebuild.
- macOS has never been run; the case check relies on `files.list` returning real names there.

Questions
1. Marker file name? **`hua.toml`** (the earlier sketch said `hooah.toml`).
2. May `hua.toml` hold settings in version 1? **No: empty or comments only, anything else is an error.**
3. Where does the marker go in Hooah Prompt? **Inside `src/`**, beside `pf.hua`.
4. Bare `use bait` from `fishing/plan.hua`: root only or own folder first? **Root only**, with an error that prints `use fishing.bait`.
5. Aliases in version 1? **Yes, `use a.b as name`, with one name per file for the whole program.** Per-file aliases later (step 11).
6. Same file under two different names in one program: error or allowed? **Error** in version 1 (it is what keeps the checker and generated C untouched).
7. Another `pf.hua` beside the importing file when `use pf` resolves from a marked root: error or warning? **Error**, naming both files and both fixes.
8. A `plugins/` folder or `TRUSTED.json` below the root: ignore, warn or error? **Error**; trust is read only from the root.
9. `hua test <folder>`: recurse by default or by flag? **Flag `--recursive`, plus the note line.**
10. Folder-test dedupe as in 2.7 (skip an imported module's examples only when that module is itself in the tested list)? **Yes.**
11. Exact letter case enforced on Windows too? **Yes.**
12. FM core line: amend (+58 B, brief 2,190 -> 2,248, golden regenerated) or keep byte-identical? **Amend (Option A).**
13. Replace impact's "look in the parents" resolver with the compiler's rule? **Yes.**
14. Build before the freeze and before training? **Yes.**
