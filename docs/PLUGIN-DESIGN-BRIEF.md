# Plugin design brief (for the Fable design pass, after usage resets)

Written 2026-12-12 from the decisions in this session. Nothing here is built.

## Goal
A project can use capabilities Hooah's core does not have (HTML, dates, sqlite, an HTTP server, TLS, images, compression) and still builds with one `hua build`. The mission does not change: small, strict, one way to write each thing.

## Decided
- Core stays small (language features every program uses, plus `sys` capabilities). Everything else is a plugin.
- Two kinds: a Hooah plugin (written in Hooah) and a native plugin (wraps an outside library, C first).
- Each plugin ships: a typed signature, the capability it needs, a fake for tests, its own FM volume, fixtures, and training rows.
- Libraries that ship with Hooah are chosen by the project, checked, and pinned. Libraries a user adds are the user's responsibility and are marked as outside the checked set.
- Hooah code never touches a library's raw pointers; the wrapper's signature is the boundary and `hua` checks every call against it.
- The first plugin is HTML (a Hooah plugin), to prove the package format before any native work.
- Must work on Windows, Linux and macOS.

## Questions the design must answer
1. Package format: manifest fields, versioning, where plugins live, how `import` finds them.
2. How a bundled C library is compiled and linked on all three systems with no user install and no second build step.
3. Capabilities: how a plugin declares what it needs (files, network, process) and how `main` hands it over.
4. What the checker verifies at the boundary (argument and result kinds, `fails` types, ownership of returned values, text and bytes).
5. Safety: what a native plugin can break (memory, the fake clock, scoped files) and how the runtime fences it; supply-chain checks for shipped libraries.
6. Tests: how a plugin's fake is written, how fixtures run it, how the manifest lists it.
7. FM and training: how a plugin's volume loads only when a task uses it, and how rows are added without retraining the core.
8. Versioning and the fixpoint: how plugin changes interact with the self-hosting bootstrap and the C-name scheme.

## Not in scope
Compiling to JavaScript or WebAssembly (program 11 in `ADMISSION.md`), and ML or data-science libraries.

## Order after the design
Plugin format, then the HTML plugin, then the next plugins by how many reference programs they unblock (see the matrix in `ADMISSION.md`).
