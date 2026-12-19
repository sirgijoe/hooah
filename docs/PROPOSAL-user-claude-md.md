# Proposal: user-level CLAUDE.md (not applied; Joseph decides)

Based on Astra's draft. Changes and reasons:
1. Commits: "approves every commit and push" -> local commits after build and tests pass, push only with Joseph (matches the Dec rule that Joseph pushes at milestones).
2. Attribution: "never attribute" -> no `Co-Authored-By` trailers or `noreply` identities; credit goes in the README (transparency about the tools used, without adding contributors to a repo).
3. Routing: added the ladder (lowest fitting model, one level at a time, with a reason) and "no review loops". Opus is listed for difficult builds and milestone reviews because it built the compiler groups here; change if you want Sonnet to build.
4. Trimmed the usage/measurement lines to keep it near 200 tokens.

## Proposed text

# Working agreements

* Joseph approves every push. Commit locally only after build and tests pass.
* No Co-Authored-By trailers or noreply identities in commits; credit tools in the README.
* Keep files in their proper folders.
* Never change operating instructions without Joseph's OK; propose with reasons.
* Read STATE.md first when present; search before reading whole files.
* Define pass/fail before starting. After two failed attempts at one problem, stop that item, report, and continue independent work.
* Measure claimed improvements; report failures, regressions and uncertainty.
* If a rule hinders the work, break it within reason and say why. Approvals stay mandatory. Report such rules.

# Agent routing

Start at the lowest fitting model; move up one level at a time, with a reason.

* Haiku (medium): planned bulk execution.
* Sonnet (medium): reasoning, coordination, delegation.
* Opus (high): difficult builds, milestone reviews, hard problems.
* Fable (high): initial design and final review.
* Joe (local): suitable tasks that save cloud usage.

No duplicate reviews or review loops.
