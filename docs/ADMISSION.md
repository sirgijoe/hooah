# What gets added to Hooah, and what the audit found (2026-12-12)

Hooah keeps its mission: small, strict, one way to write each thing. It should also be enough that a solo developer writes their everyday programs in it and uses Python or Rust only when there is no other way.

## The scope rule

Hooah does not try to replace other languages. It tries to make sure nobody has to use it together with another one in the same program. A program is either entirely inside Hooah's scope and needs nothing else, or it is plainly outside and belongs wholly to another language. A program that is 90% Hooah and 10% something else is the failure to prevent, because it gets rewritten in the other language.

Inside the scope (must be buildable end to end): scripts and command-line tools, desktop apps, bots and background services, small web services and apps, data cleaning and reports, AI agents, static sites, games and simulations, system glue.

Outside the scope, said plainly so nobody starts and then stalls: machine learning and data science, mobile apps, embedded and firmware work, and anything that must run inside a browser (until a browser target exists, see program 11).

## The goal behind the test

One toolchain per project: a whole program builds with one `hua build`. Every gap that sends someone to another language also sends them to a second build system, and that makes not using Hooah the easier choice. So covering what programs need inside Hooah comes first; calling out to other languages is the last resort, not the plan.

## How things get added: core or plugin

Core holds only language features that every program uses (`map/keep/any`, sets, `Bytes`, `json.Value`) and the capabilities in `sys`. Everything else is a plugin: HTML, XML, YAML, TOML, Markdown, dates, sqlite, an HTTP server, gzip, and so on. A plugin is a package with a typed signature, the capability it needs (if any), a fake for tests, and its own FM volume. It is loaded and bundled by `hua build`, so a project still builds with one command.

Two kinds: a Hooah plugin is written in Hooah (HTML, Markdown, dates can be), and a native plugin wraps an outside library (sqlite, TLS, images). Hooah plugins need only the package format; native plugins also need the foreign-call design. So the first step is the plugin format, and the first plugin (HTML) proves it.

## The admission test

A feature goes in only if all of these hold:
1. **Efficient:** programs that do not use it pay nothing.
2. **Secure:** anything that touches the outside world comes through a capability handed to `main` (like `sys.files`), and has a fake for tests.
3. **AI-friendly:** exactly one way to write it; a wrong use is a compile error that says what to write; a held-out benchmark shows the 4B/9B models use it correctly after training.
4. **Human-readable:** the signature shows what it needs and how it fails (`fails E`, capability arguments).
5. **Not already writable:** if a few lines of Hooah using existing pieces do it, it is an example, not a built-in.
6. **Shipped whole:** an FM section (a new volume if it is not needed by every program; Core stays small), a fixture that failed before, and training rows.

Out by design: classes and inheritance, closures, generators, `eval`, shared-memory threads, raw pointers.

## Audit: what exists (found in `docs/FM.md` and the checker)

Data formats: json (typed `parse<T>`, `emit`, `emit_pretty`) and csv are in. HTML, XML, YAML, TOML, INI and Markdown are not: none is in the docs, the checker or the runtime.

Also in: io, fs (real and fake, scoped read-only), path, time (`now_ms`, `from_ms`, `iso` only), rand, json (typed `parse<T>`), csv, regex, http client, proc, ai, jobs, ui, hash.sha, base64, zip, text functions, `sys.args`, `sys.env`.

## Audit: gaps, in the order I would build them

| # | Gap | Tier | Why |
|---|---|---|---|
| 0 | Plugins: a declared way for `hua build` to bundle and call an outside library (C first) | foundation | raised by Joseph several times (2026-12-01 as FM expansions, 2026-12-07 as a plugin mechanism); not in the compiler today. `hua` itself compiles and links the bundled library, so a project still builds with one command. Each plugin has a typed signature, a capability handed to `main`, a fake for tests, and its own FM volume. This is how sqlite, TLS, image and crypto libraries come in without being rewritten in Hooah. Needs its own design (it touches the security story) |
| 1 | `xs.map/keep/any(rule)` | language, Core | approved; removes the most common hand-written loop |
| 2 | `json.Value` type | language | untyped JSON is only partly checked at run time |
| 3 | Sets | language, Core | de-duplicate and membership without a map of `true` |
| 4 | `Bytes` type | language | text stops at a NUL byte, so binary files and network bodies cannot be handled |
| 4b | (plugin) Markup and config formats: `html` (parse to a typed tree, build, escape), `xml`, `yaml`, `toml`, `ini`, `markdown` to HTML | library volume | most real programs read or write one of these; same `parse<T>` / `emit` shape as `json` and `csv`, with typed `fails` errors; `html.escape` also closes a whole class of injection bugs |
| 5 | (plugin) Dates: parse, add, difference, weekday, time zones | library volume | `time` only has `now_ms`, `from_ms`, `iso` |
| 6 | `http.Error` (typed) instead of `fails Text` | library | matches `fs.Error` and `regex.Error` |
| 7 | File info and walking: size, modified time, recursive list, copy, temp files | library | everyday scripting |
| 8 | Command-line flags helper (on top of `sys.args`) | library | one way to parse flags |
| 9 | Math: `pow`, `log`, trig, `clamp` | library | `.sqrt` is the only one in FM |
| 10 | (native plugin) sqlite behind a capability | library volume | most small apps need a database |
| 11 | (native plugin) HTTP server and sockets behind a capability | library volume | local tools and agents |
| 12 | uuid, hmac/sha256 with a clear name, URL encode/parse, gzip | library | small, typed, common |

| 14 | Formatter, module sharing, language server | tooling | after the language settles |

Items 1-4 change the language and need Fable's design review. Items 5-12 are library volumes and can be built in any order by need. Item 0 (plugins) needs its own design first; it is the one that can break the security story, and several later items (10-12) are best delivered through it.

Unconfirmed: whether any of these exist in the compiler but are missing from FM (the audit read FM and the checker's built-in names, not every test).

## Reference programs (the coverage matrix)

A program counts as covered only when every capability it needs exists. The number to watch is how many of the 11 can be built end to end. Status as of 2026-12-12, from this audit; to be re-checked by building each one.

| # | Program | Needs | Missing today | Covered |
|---|---|---|---|---|
| 1 | Command-line file tool | files, path, args, regex | file size and modified time, recursive walk, copy | no |
| 2 | Web scraper and report builder | http, HTML parse, CSV/JSON out | HTML, typed http errors | no |
| 3 | Small web app with a database | http server, sqlite, HTML, JSON | server, sqlite, HTML | no |
| 4 | Local desktop app | ui, files, JSON settings | none known (ui unverified on macOS) | yes |
| 5 | Background service or bot | http, schedule, logging, JSON, dates | logging, dates | no |
| 6 | Data cleaning and reports | CSV, dates, math, grouping, sets | dates, math, sets, `map/keep/any` | no |
| 7 | AI agent (like Joe) | http, JSON, files, proc, ai | `json.Value`, streaming process output | no |
| 8 | Static site generator | Markdown, HTML, files, templates | Markdown, HTML | no |
| 9 | Game or simulation | ui, rand, timing, math | math | no |
| 10 | System glue | proc, env, archives, hashing | gzip, streaming process output | no |
| 11 | Interactive web page | browser target (compile to JS or WebAssembly) | the whole target | no, and outside scope until built |

Build order: plugins first (design), then the gaps that unblock the most programs. Today that is: `map/keep/any`, HTML, math, dates, sets, `json.Value`, file info and walking, sqlite, an HTTP server, Markdown, logging, streaming process output, gzip. Program 11 needs its own design; it is the one place a Hooah backend plus a JavaScript front end would force mixing two languages.
