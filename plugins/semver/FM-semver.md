# FM-semver

`use semver` is a pure-Hooah Semantic Versioning 2.0.0 parser, formatter, comparator, bumper, and range matcher. It requires no capabilities (`needs: []`) and supports strict SemVer 2.0.0 parsing, section 11 precedence ordering (ignoring build metadata), bumping, and npm-style ranges (`^`, `~`, `>`, `>=`, `<`, `<=`, `=`, `x`-ranges, hyphen ranges `a - b`, space-separated AND, and `||` OR).

- **Types:**
  - `Error`:
    - `SvBadVersion(why Text)` — empty/oversized string (> 4096 bytes), missing `major.minor.patch`, leading `v` or leading zeros, or invalid pre-release/build identifiers.
    - `SvBadRange(why Text)` — malformed range, > 64 `||` clauses, > 64 comparators per clause, or > 4096 bytes.
    - `SvMisuse(why Text)` — invalid pre-release tag in `bump_prerelease`.
  - `Version`: `major Int`, `minor Int`, `patch Int`, `pre [Text]`, `build [Text]`.
  - `Comparator`: `op Text`, `ver Version`.
  - `Range`: `clauses [[Comparator]]`.

- **Rules:**
  - `parse(s Text) Version fails Error` — parses strict SemVer 2.0.0.
  - `format(v Version) Text` — formats `major.minor.patch[-pre][+build]`.
  - `compare(a Version, b Version) Int` — returns `-1`, `0`, or `1` per SemVer 2.0.0 section 11 (ignores `build`).
  - `bump_major(v Version) Version`, `bump_minor(v Version) Version`, `bump_patch(v Version) Version`, `bump_prerelease(v Version, tag Text) Version fails Error`.
  - `parse_range(s Text) Range fails Error`, `satisfies(v Version, r Range) Bool`, `matches(version_str Text, range_str Text) Bool fails Error`.
  - `error_text(e Error) Text`.

- **Not supported:** Non-strict `v`-prefixed versions in `parse`, > 64 `||` clauses or > 64 comparators per clause.

- **Common mistakes:**
  - Passing `"v1.2.3"` to `parse` (SemVer 2.0.0 does not include a `v` prefix; returns `SvBadVersion`).
  - Expecting `"1.2.3-alpha.1"` to match `"^1.2.3"` (pre-release versions only match an AND-clause that explicitly has a pre-release comparator with the same `major.minor.patch`).
  - Writing `"1.0.0-2.0.0"` without spaces around `-` for a hyphen range (`1.0.0 - 2.0.0` requires ` - ` with spaces).
  - Expecting `compare` to distinguish `"1.0.0+a"` and `"1.0.0+b"` (build metadata does not affect precedence, so `compare` returns `0`).

### Examples

1. Basic range matching:
```
use semver

rule check_compat(ver Text, rng Text) Bool fails semver.Error
    semver.matches(ver, rng)
end

>> check_compat("1.4.2", "^1.2.0") == Pass(true)
>> check_compat("2.0.0", "^1.2.0") == Pass(false)
```

2. Error handling:
```
use semver

rule safe_parse(s Text) Text
    when semver.parse(s)
        Fail(e) => semver.error_text(e)
        Pass(v) => semver.format(v)
    end
end

>> safe_parse("v1.0.0") == "bad version: invalid major `v1`"
>> safe_parse("1.2.3-beta.1+build.9") == "1.2.3-beta.1+build.9"
```

3. Precedence ordering:
```
use semver

rule order_check() Bool fails semver.Error
    a = semver.parse("1.0.0-alpha.1")?
    b = semver.parse("1.0.0-beta")?
    c = semver.parse("1.0.0")?
    Pass(semver.compare(a, b) < 0 and semver.compare(b, c) < 0)
end

>> order_check() == Pass(true)
```

4. Bumping versions:
```
use semver

rule bump_flow() Text fails semver.Error
    v = semver.parse("1.2.3")?
    v1 = semver.bump_minor(v)
    v2 = semver.bump_prerelease(v1, "rc")?
    Pass(semver.format(v2))
end

>> bump_flow() == Pass("1.3.1-rc.0")
```
