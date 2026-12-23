# What gets added to Hooah, and what the audit found (2026-12-12)

Hooah keeps its mission: small, strict, one way to write each thing. It should also be enough that a solo developer writes their everyday programs in it and uses Python or Rust only when there is no other way.

## Who Hooah is for (Joseph, 2026-12-23)

Hooah is for anyone and any model that writes code, and for the people who read it. The language is not built around a model: models are built around languages. Small local models benefit from the same strictness as the largest ones, and they work in the part of the language they can handle; the field manual loads only what a task needs, so they never have to see the rest. What one size of model can or cannot write is not a reason to leave a feature out, cut one, or weaken one. The tests for a feature are: the checker can verify it, it behaves the same on every machine, and it earns its place in shorter programs or new capability.

## The scope rule

Hooah does not try to replace other languages. It tries to make sure nobody has to use it together with another one in the same program. A program is either entirely inside Hooah's scope and needs nothing else, or it is plainly outside and belongs wholly to another language. A program that is 90% Hooah and 10% something else is the failure to prevent, because it gets rewritten in the other language.

Inside the scope (must be buildable end to end): scripts and command-line tools, desktop apps, phone apps for Android and iPhone (to be built; added 2026-12-23), bots and background services, small web services and apps, data cleaning and reports, AI agents, static sites, games and simulations, system glue.

Outside the scope, said plainly so nobody starts and then stalls: training machine learning models, embedded and firmware work, and anything that must run inside a browser (until a browser target exists, see program 11).

If someone wants to do something with Hooah, it should be possible, as long as it does not hurt the language. "Outside the scope" means Hooah does not do the heavy work itself, not that it is forbidden. (Joseph, 2026-12-23)

## The goal behind the test

One toolchain per project: a whole program builds with one `hua build`. Every gap that sends someone to another language also sends them to a second build system, and that makes not using Hooah the easier choice. So covering what programs need inside Hooah comes first; calling out to other languages is the last resort, not the plan.

## How things get added: core or plugin

Core holds only language features that every program uses (`map/keep/any`, sets, `Bytes`, `json.Value`) and the capabilities in `sys`. Everything else is a plugin: HTML, XML, YAML, TOML, Markdown, dates, sqlite, an HTTP server, gzip, and so on. A plugin is a package with a typed signature, the capability it needs (if any), a fake for tests, and its own FM volume. It is loaded and bundled by `hua build`, so a project still builds with one command.

Two kinds: a Hooah plugin is written in Hooah (HTML, Markdown, dates can be), and a native plugin wraps an outside library (sqlite, TLS, images). Hooah plugins need only the package format; native plugins also need the foreign-call design. So the first step is the plugin format, and the first plugin (HTML) proves it.

## The admission test

A feature goes in only if all of these hold:
1. **Efficient:** programs that do not use it pay nothing.
2. **Secure:** anything that touches the outside world comes through a capability handed to `main` (like `sys.files`), and has a fake for tests.
3. **AI-friendly:** exactly one way to write it; a wrong use is a compile error that says what to write. This is judged for any model that writes Hooah. A feature is never refused because a small model cannot use it (see "Who Hooah is for" above).
4. **Human-readable:** the signature shows what it needs and how it fails (`fails E`, capability arguments).
5. **Not already writable:** if a few lines of Hooah using existing pieces do it, it is an example, not a built-in.
6. **Shipped whole:** an FM section (a new volume if it is not needed by every program; Core stays small), a fixture that failed before, and training rows.

Out by design: classes and inheritance, `eval`, shared-memory threads, raw pointers. Closures and generators were on this list until 2026-12-23; that refusal leaned on what a small model can write, so both are being re-judged in `docs/DESIGN-language-additions.md`.

## Audit: what exists (updated 2026-12-14)

Core: json (typed `parse<T>`, `json.Value`, `emit`, `emit_pretty`), csv, regex, `Bytes`, sets, `map/keep/any`, io, fs (real, fake, scoped), path, time, rand, http client (typed errors, HTTPS without curl on Linux and macOS), net (TCP, UDP), signals, proc (streaming, two-way pipes), ai, jobs, ui, hash (sha, hmac), base64, zip, gzip, text functions, args, env.

Plugins (24): audio, bignum, dates, flags, html, httpd, image, ini, log, markdown, nativedemo, pdf, postgres, smtp, sqlite, tls, toml, unicode, url, uuid, websocket, xml, yaml, zones.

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
| 1 | Command-line file tool | files, path, args, regex | none | yes (examples\reference\01-filetool) |
| 2 | Web scraper and report builder | http, HTML parse, CSV/JSON out | none | yes (02-scraper) |
| 3 | Small web app with a database | http server, sqlite, HTML, JSON | none | yes (03-webapp) |
| 4 | Local desktop app | ui, files, JSON settings | macOS windows unverified | yes (04-taskboard) |
| 5 | Background service or bot | http, schedule, logging, JSON, dates | none | yes (05-watchbot) |
| 6 | Data cleaning and reports | CSV, dates, math, grouping, sets | none | yes (06-data-report) |
| 7 | AI agent (like Joe) | http, JSON, files, proc, ai | none | yes (07-ai-agent) |
| 8 | Static site generator | Markdown, HTML, files, templates | none | yes (08-site-generator) |
| 9 | Game or simulation | ui, rand, timing, math, images, sound | macOS unverified | yes (09-game) |
| 10 | System glue | proc, env, archives, hashing | none | yes (10-system-glue) |
| 11 | Interactive web page | browser target (compile to JS or WebAssembly) | the whole target (phase 10) | no, and outside scope until built |

Status 2026-12-14: 10 of 11 build end to end on Windows and Linux; macOS not yet run.

Remaining: program 11 needs the browser target (its own design); everything else on the list above is built. Items still open: HTTPS in `httpd`, MySQL and other databases, a system trust store for TLS.
