# semver plugin notes

## Admission check (`docs/ADMISSION.md`)
- **Passes admission:** SemVer 2.0.0 parsing, formatting, total ordering (pre-release precedence rules, ignoring build metadata), bumping, and npm-style range matching (`^`, `~`, `>`, `>=`, `<`, `<=`, `=`, `x`-ranges, hyphen ranges, space-separated AND, `||` OR) cannot be built in a few lines of core Hooah. It has `needs: []`.

## Design & assumptions
- **Variant names:** Prefixed with `Sv` (`SvBadVersion`, `SvBadRange`, `SvMisuse`) to avoid clashes across modules.
- **Strict SemVer 2.0.0:** `parse` rejects leading `v` (e.g. `v1.0.0`), leading zeros on numeric components (`01.0.0`, `-01`), and empty identifiers.
- **Pre-release range rule:** Following node-semver, a version with pre-release tags only matches an AND-clause if at least one comparator in that clause has the same `(major, minor, patch)` tuple and also has a pre-release tag.
- **Hostile input bounds:** Strings > 4096 bytes, > 64 `||` clauses, or > 64 comparators per clause are rejected with `SvBadVersion`/`SvBadRange`.
- **`files` in `plugin.json`:** Left with placeholder hashes as instructed (`hua pin` is not run).
