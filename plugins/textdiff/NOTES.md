# textdiff plugin notes

## Admission check (`docs/ADMISSION.md`)
- **Passes admission:** Line-based linear-space Myers diff, unified diff generation with context lines and missing-trailing-newline markers, and unified diff patch application with conflict detection cannot be built in a few lines of core Hooah. It has `needs: []`.

## Design & assumptions
- **Variant names:** Prefixed with `Td` (`TdEqual`, `TdDelete`, `TdInsert`, `TdTooBig`, `TdBadPatch`, `TdConflict`, `TdMisuse`) to avoid clashes across modules.
- **Linear-space Myers:** Common prefix/suffix lines are stripped in `O(N)` first; the remaining core uses Myers' divide-and-conquer middle-snake algorithm (`O(N + M)` memory, no `O(D^2)` trace matrix).
- **Caps:** Default `max_lines = 20000` (sum of remaining non-common lines) and `max_edits = 5000` (if exceeded, returns `Fail(TdTooBig(...))`).
- **Line endings:** `\r\n` is normalized to `\n` when splitting lines. Empty `""` has `0` lines; trailing `\n` is tracked and emitted/applied via `\ No newline at end of file`.
- **`files` in `plugin.json`:** Left with placeholder hashes as instructed (`hua pin` is not run).
