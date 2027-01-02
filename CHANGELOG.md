# Changelog

All notable changes to Hooah are documented in this file.

## [Unreleased]

Not released: there is no tag or published release for this work yet.

### Breaking changes
- A `when` over `event.Event` needs an arm for the new `Signal(name)` (or `_`): after `w.catch`, the event loop hands on SIGHUP, SIGUSR1 and SIGUSR2.
- A native plugin whose C code asks the system for random bytes lists `random` in `needs`, and `hua trust` says so. The shipped `tls` now needs `random` too, and `sqlite` needs `["fs", "random"]`. A Hooah plugin cannot list it; it takes a `rand.Source` (`rand`).
- `httpd`: `start`, `new_server` and `serve` take a clock, and the plugin needs `clock`. A whole request has 5 minutes and a whole answer 10 (`Limits.request_ms`, `reply_ms`; 0 is off).
- `postgres`: a password the server asks for in clear or as md5 goes out only over TLS; `allow_plain_password(o)` lets it go without, for a server on the same machine. SCRAM and trust logins are as before.
- `websocket`: `connect`, `accept`, `start_client`, `start_server`, `client_over` and `server_over` take a clock, and the plugin needs `clock`. A whole opening handshake has 60 seconds (`with_handshake_ms`; 0 is off).
- `proc.Runner.run(cmd)` is now `run_shell(cmd)`; the error for `.run` names `.run_shell` and `.run_args`.
- `u.clip_get()` now returns `Text?` (`Hold("")` when the clipboard is empty, `Absent` when it cannot be read: another program keeps it, or it holds no text).
- A value whose type the compiler does not know is a compile error where it is used, and large rules reach the recursion limit earlier (both described below).
- A plugin's `needs` also count what its rules return, the types inside a rule type (`rule(fs.Files)`), its inline rules, and what a generic rule is called with. The shipped `tls` lists `event` now: its streams are handed the event loop they wait on. A program that hands a capability, or a record that holds one, to a generic rule of a plugin that does not list it gets an error.
- A list or map literal with an `action` inside one item (`[plain, [act]]`) is a list of actions as a whole, so it no longer fits where rules are wanted.
- A capability method on a value that is not a capability of its kind is fault R813.
- Printing to a terminal shows control and direction characters as `\u{..}`; `out.write_bytes` stays raw.

### Language and runtime
- `x.context("msg")` on a Result with a `Text` error: a failure reads `msg: <original>`. A typed error is refused; use `.or_err` first.
- Fault report to a file: `files.fault_report(path)` in the program, or `HUA_FAULT_FILE=path` set by the user. A fault then also adds its message, stack and time to that file.
- `use embed`: `embed.file("path")` is a project file as `Text` and `embed.bytes("path")` as `Bytes`, compiled into the program. The path is a literal inside the project; a file over 16 MiB is refused.
- `net`: `n.close_write(conn)` ends sending while the answer can still be read; `n.set_option(id, name, value)` sets `nodelay`, `keepalive`, `broadcast`, `multicast_loop` and `multicast_ttl`; `n.udp_bind_shared`, `n.join_group`, `n.leave_group` and `n.multicast_via` are for multicast.
- `signal`: `w.catch(name)` takes SIGHUP, SIGUSR1 or SIGUSR2, which then reach a loop that watches `w` as `event.Signal(name)` and are not a stop. On Windows `catch` answers `false`; only `w.trigger` sends one there.
- `proc`: `runner.with_only_env(vars)` gives the child only the variables named (give `PATH`; Windows programs may need `SystemRoot`).
- `http`: `client.public_only()` refuses every hop that is not a public address (`http.Failed`). It does not work through a proxy, and not yet on Windows.
- `rand`: `rng.secret_bytes(n)` and `rng.secret_int(lo, hi)` come from the system only and fault (R811) on a fake; `hua check` warns when `main` can reach `rand.fake`.
- `t.visible` gives the text as a terminal prints it. `fs.fake_links(routes, links)` is a fake file system with symbolic links, and a file's info has `.mode` (permission bits; 0 on Windows).
- `clock.sleep` on macOS ends a long wait on time: the last 12 ms are a wait of their own.
- `events.next(ms)` on Linux ends a long wait on time, also in a niced program (it could end late by 0.5 % of the time, 10 ms of 2000).
- A variable, parameter, pattern name or constant with the name of a module works: `path.join(" ")` on a list called `path` stopped the compiler with fault R803, and `math.round(2)` on a Float called `math` gave `2` for `2.57`. The same for a name `sys` outside `main`, and for `_unused_0` beside an inline rule with `_`.
- Names that were silently read as something else are errors: a constant or a parameter of an inline rule named like a choice variant or `Absent`, and a variable that holds a rule and is named like a data type or `Pass`, `Fail`, `Hold`, `Text`, `Int` and the like.
- Screen readers can read `ui` windows: `u.control(role, name, value, state, x, y, w, h)` describes a drawn control, `u.controls_done()` publishes the list (UI Automation, NSAccessibility, AT-SPI), `u.fake_controls()` reads it in tests.
- Input methods: `u.step` answers `compose:<caret>:<text>` while text is composed (commits stay `text:`), `u.ime_at(x, y, h)` places the candidate list, `u.fake_ime()` reads it back in tests. Real windows compose on Windows only so far.
- macOS: files dropped on the main window arrive as `drop:<path>` events.
- `ui`: `u.outline(x, y, w, h, color)` draws a 1-pixel rectangle, `u.blend(x, y, w, h, color, alpha)` a see-through one, and `u.min_size(w, h)` is the smallest size a person can drag a window to.
- `ui`: a close the program can refuse (`u.ask_close`, `u.close`), cursor shape, pointer grab and relative motion, pictures and lists of files on the clipboard, and `scale:` when the dpi changes on a second window (Windows) or while running (X11).
- `sys.admin` (`admin.Admin`, apart from `proc.Runner`): `is_admin`, `run_elevated(program, [args])`, and `admin.fake(is_admin, codes)`, which refuses what it does not list. `admin` is now a module name.
- The bounds of a range, what a method is called on, and the index of an assignment target run left to right with the rest of the expression, so the leftmost fault or `?` wins with every C compiler. In `g[f()].add(h())` the call `f()` ran twice; it runs once.
- A very large written list, set or map (100,000 items) compiles in seconds: the C compiler gets it in pieces. A written set of more than 64 items did not compile; it does.
- Fewer copies: `r = f(x, r.n)` and `s = f(x)` with a later `r = s` change `x` in place when the old `r` still holds it; so do `r = f(r.items, r.n)` and `f(g(x))`.
- The recursion limit (R815) is worked out from the source: a rule of more than 24 expressions counts for one call per 8 of them (128 at most), so a program stops at the same call with every C compiler. Large rules stop earlier than before; up to 24 expressions the limit stays 400,000 calls. The stack is looked at on every call of a large rule.
- Faster: `contains`, `starts_with`, `ends_with`, `index_of`, `max` and `min` are no longer read into temporaries to keep the order, where they can neither fault nor have an effect.
- A value whose type the compiler does not know is a compile error where an operator, an index, a slice, a field, a method, a loop or `when` uses it. An empty `[]`, `{}` or `Absent` takes its type from the place it goes to.
- `http` on Linux and macOS trusts the system's certificate store (the built-in Mozilla roots only where there is none), so a locally added root works; `SSL_CERT_FILE` still adds to it. macOS and Windows use the system's proxy settings; Windows also reads `http_proxy`, `https_proxy` and `no_proxy`.
- `plugins/supervise`: a parent restarts a faulted worker with a growing delay and a limit, passes stop requests on and keeps the listening port (`runner.ask_stop`, `n.share`).
- Generics: a module's generic rule keeps the caller's types apart from its own of the same name and reads its own constants; type parameters work inside `[Box<T>]()`, in inline rules and in `Cell`; a generic record of plain data goes in a `Cell`; a generic rule used as a value is an error; types nested more than 200 deep are an error.
- Generic records: `data Box<T>`, `data Pair<A, B>`, `data Tree<T>` with `kids [Tree<T>]`. The arguments give the types (`Box(42)`) or you write them (`Box<[Int]>([])`).
- Deeply nested calls and brackets (up to the limit of 200) also build with an older clang, which stops at 256 nested brackets in C by default.
- `>>` examples that fault after opening `ui.fake` windows free them, and the checked run mode (`HUA_VERIFY=1`) frees the type names it does not keep.
- `http`: no arithmetic on a buffer that was not allocated yet (found by the undefined behaviour sanitizer of clang; harmless).
- No fixed limit on open sockets, running and adopted programs, HTTP streams, background jobs, windows, nested clip areas and the length of a drawn line of text.
- `ui` text takes characters the bundled Inter font lacks from the fonts of the system; only what no font has is drawn as a box.
- `match`, and an `elif` after a finished `if`, report one error: the whole block is skipped, not only its first line.
- `regex.replace` takes capture group references: `$1` to `$9`, `$0` for the whole match and `$$` for a `$`.
- A regex class range may end in `\n`, `\r` or `\t`.
- `ui.draw_text` draws a box for a character the built-in font lacks (CJK, emoji) instead of nothing; joiners and variation selectors stay invisible.
- `files.move` to another file system moves the file on Linux and macOS (it is copied, then the old one removed). A folder or a link is refused with a message that says so.
- Compile errors say what to write for block words used as names, `mod`, tuples, a rule inside `data`, a hidden module and foreign Option names.
- `u.place` and `u.geometry` act on the window `u.target` chose (they always took the main one). After that window was closed, `u.place` answers `false` until the next `u.target`.
- `memcached`, `mysql`, `postgres`: bytes the server sends beyond the end of a reply close the connection with a protocol error, so they are never read as the next answer.
- Files dropped on a window all arrive, however many they are and however long a path is: more than 511 files, or a path over about 1,090 bytes, were lost while the program they came from was told that the drop worked.
- Linux: files dropped on a window arrive as `drop:<path>` events, as on Windows.
- `install.sh` and `install.ps1` install a released Hooah into `~/.hooah` after checking its SHA-256; `tools/package.sh` and a release workflow started by hand build the archives as a draft release. The workflow has never been run and there is no release, so the install scripts have nothing to download yet; they are tested against an archive built locally.

### CLI, plugins and tests
- `hua pack <file> [-o folder] [--target windows|linux|macos] [-Gui]` makes a Windows folder, a Linux folder and a macOS app of one program, each with its licence files. The bundled compiler (`hua toolchain`) builds all three from any system; another C compiler builds only for its own. A program whose plugins need Apple's frameworks is packed for macOS on a Mac. The test runs the program built for its own system and only inspects the others. Nothing is signed.
- `hua pack` leaves out a licence file that is a link out of the project, and names it. One that stays in the project is packed as before.
- `hua mcp` on Windows answers by the name alone when a path is on another computer or on a drive that is not the root's.
- `hua.exe` and `hua.cmd` start PowerShell by its full path in the system folder.
- `hua fmt`, `rename`, `patch`, `lsp` and `mcp`: fixes for unusual input. A symbolic link stays a link, a byte order mark is kept, `patch` leaves the examples of other rules alone, `rename` keeps a field label that has the rule's name, `lsp` reads percent-encoded paths and counts columns in UTF-16, and `mcp` drops a cached answer when a file it came from changes.
- Plugins, stricter with damaged or hostile input, each with tests: `dates`, `html`, `ini`, `ipnet`, `semver`, `tar`, `textdiff`, `toml`, `unicode`, `xml`, `yaml`, `zones`; `memcached`, `mqtt`, `mysql`, `postgres`, `redis`, `sqlite`; `smtp`, `websocket`, `jwt`, `log`, `sigv4`, `totp`, `cron`; and the native parts of `audio`, `image`, `secrets`, `sysinfo`, `tls` and `watch`.
  - `cron`: day of month and day of week are joined by "or" only when neither field starts with `*`.
  - `httpd`: a request that arrives in pieces is read once, not again from its start with every piece. The size lines of a chunked body have a limit (16 times `max_body` plus 64 KiB, then 413). A quiet connection ends by its deadline only, no longer after 250 turns of `step`.
  - `websocket`: a message may come in 16,384 frames plus one for each 64 bytes of `max_message`; messages and frames in many small pieces are joined faster.
  - `jwt`: a `crit` header is refused by `verify`.
  - `log`: control characters in messages, keys and values are escaped.
  - `mqtt`: a wildcard in a published or will topic, and a string or will payload over 65,535 bytes, are `MqMisuse`.
  - `postgres`: `commit` on a failed transaction is an error (`PgServer` 25P02).
  - `sigv4`: control characters, a header spelled twice and a bad method are refused.
- New plugin `textedit`: a multi-line text editor widget over `ui` (cursor, selection, clipboard, undo and redo, scrolling, word wrap).
- New plugin `menus`: a drop-down choice list and an in-window menu bar over `ui`.
- Plugin `pdf` reads PDFs: `pdf.open_file` / `open_bytes`, `count_pages`, `page_size`, `info` and `page_text` (text in reading order). Encrypted and damaged files are errors. The plugin now needs `fs`.
- `editors/agents/` has an MCP config and agent instructions to copy into a project that uses Hooah.
- New plugin `serial`: USB and other serial ports on Windows, Linux and macOS (`hua fm --topic serial`).
- `hua run` hands the program's output on byte for byte when started from `hua.cmd` or `hua.exe`.
- On Windows, `hua test <folder>` says when there are no tests.
- Corrected stale lines in the `httpd`, `smtp`, `tls`, `unicode`, `websocket` and `zones` plugin manuals.
- `tools/run_manifest.ps1` and `tools/run_winsuites.ps1` can run in parallel (`-j N`); CI jobs and suites run side by side.
- `tools/suites.txt` lists the Linux and macOS test suites once; `tools/run_suites.sh` runs them for both `tools/gate` and CI.
- `tools/prepush.ps1` checks a commit on Windows, Linux (through WSL) and a Mac (over SSH) before it is pushed.
- 2,980 fixtures in `compiler/tests/MANIFEST.txt`.

## [3.0.0] - 2026-12-31 (Core Freeze)

### Compiler & Language
- **Iterative binary-expression checking:** Replaced deep recursion in left-spine binary chains with an iterative loop and restored the 1,500-operator chain limit without stack overflow.
- **Strict open-type soundness:** Under `--strict`, collections whose item type remains unknown at the end of a rule and method calls on unknown-typed receivers are compile errors; `[Nothing]` lists and nested open collection literals are rejected.
- **Uncalled generic body checking:** Generic rule bodies are pre-checked once with a placeholder type even when never instantiated.
- **Large collection literals:** List, set, and map literals with more than 64 items are hoisted with O(N) codegen and periodic temporary sweeps (20,000-item lists and 10,000-entry maps compile and run cleanly).
- **Nested f-string cap:** Nested f-strings are capped at 32 levels to prevent checker hangs.
- **Integer remainder edge case:** `min Int % -1` returns `0` cleanly (runtime and constant folding).
- **Self-hosting seed reliability:** `compiler/rebuild.ps1 -UpdateSeed` now always verifies and updates `compiler/bootstrap/hua.c` against `build/bootstrap/gen2.c` byte-for-byte.

### Runtime & Standard Library
- **Linear-time regex engine:** Upgraded PikeVM to single-pass O(N×M) leftmost-first search (`a*c` on 100,000 `a`s completes in ~1 ms); added compile-step cap, fixed `a{1}?`, and strictly rejected stacked repeats, repeated anchors, and reversed character ranges.
- **POSIX child `SIGPIPE`:** Reset `SIGPIPE` to `SIG_DFL` in forked children before `execvp`.
- **Windows locked-file errors:** Reading a file locked by another process returns `fs.Failed` (or `fs.Denied` for permission errors) instead of `fs.NotFound`.
- **Process stdout NUL handling:** `proc.Result.stdout` replaces NUL and invalid UTF-8 bytes with U+FFFD (matching `stderr` and `sys.read_line`) instead of silently truncating at the first NUL byte.
- **Unicode whitespace in `.words`:** `.words` splits on the same Unicode spaces as `.trim` (including U+00A0 and U+3000).
- **Input safety:** `sys.read_line` enforces the 128 MiB text limit cleanly with `R809`.

### Trust, Pinning & Shipped Plugins
- **Isolated native plugin staging:** Native plugins compile from a staged folder containing only pinned files; every pinned file's actual staged bytes are hashed into the object cache key.
- **Pinning hardening:** Recursive `hua pin` covers both include directories and source parent directories; nesting depth > 16 is rejected; `#include` paths with `..` or absolute paths are rejected; project plugins cannot shadow dependencies of shipped plugins.
- **`ipnet`:** IPv4-mapped (`::ffff:0:0/96`), IPv4-compatible (`::/96`), NAT64 (`64:ff9b::/96`), and 6to4 (`2002::/16`) addresses are classified and checked in IPv4 `contains(net, addr)` consistently.
- **`httpd`:** Added idle-read stall timeout so idle connections cannot starve the server.
- **Plugin overflow & parse fixes:** Fixed `bignum.dec_parse("+-5")`, `semver` spaced comparator ranges (`>= 1.0.0 < 2.0.0`) and component overflow, `cron` step overflow, `dates.add_months` year overflow, and `jwt` out-of-range float `exp` claims.

### CLI, Tools & Launchers
- **Native Windows launcher (`tools/hua_launcher.c` -> `hua.exe`):** Eliminates `cmd.exe` metacharacter parsing (BatBadBut), forwards all arguments losslessly to `hua.ps1`, and runs direct compiler tools (`--version`, `fmt`, `outline`, `lsp`, `new`, etc.) without PowerShell startup overhead.
- **`hua.ps1` fixes:** Fixed PowerShell stdout capture/redirection (`$x = & .\hua.ps1 run ...` and `> out.txt`) and scoped `--allow-slow` so program arguments after `--` are preserved.
- **Tooling fixes:** Added `--version` / `-V`; `hua new` rejects keywords and Windows reserved device names; `hua patch --stdin` without `--add` refuses extra declarations; `hua fmt` handles `data`/`choice` fields named after keywords (`data`, `when`, `each`, `if`, `while`) and passes `--check` on all compiler sources; `hua lsp` returns JSON-RPC `-32600` on negative, oversized, or overflowing `Content-Length`.

### Process & CI
- Aligned `.github/workflows/ci.yml` with `tools/gate` (added formatting check, generics, `FM.md` suites, size budgets, job timeouts, and an ASan+UBSan sanitizer job).
- Added automatic pruning to `build/rt` and `build/plug` caches in `hua.ps1` and `hua.sh`.
- Verified `2,795` fixtures in `compiler/tests/MANIFEST.txt`.
