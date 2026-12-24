# FM-textdiff

`use textdiff` is a pure-Hooah line-based diff and unified patch library. It requires no capabilities (`needs: []`) and uses Myers' linear-space divide-and-conquer algorithm (`O(N + M)` memory, no `O(D^2)` trace matrix) after stripping common prefix/suffix lines. It handles empty inputs, missing trailing newlines (`\ No newline at end of file`), and configurable size/edit caps.

- **Types:**
  - `Op`: `TdEqual(line Text)`, `TdDelete(line Text)`, `TdInsert(line Text)`.
  - `Error`:
    - `TdTooBig(why Text)` — changed region exceeded `max_lines` (default `20000`) or edit distance exceeded `max_edits` (default `5000`).
    - `TdBadPatch(why Text)` — malformed unified diff header, `@@` hunk range, invalid line prefix, or hunk line-count mismatch.
    - `TdConflict(why Text)` — hunk position out of range, or context/deleted line does not match `target`.
    - `TdMisuse(why Text)` — `max_lines <= 0`, `max_edits <= 0`, or `context_lines < 0`.

- **Rules:**
  - `diff(old_text Text, new_text Text) [Op] fails Error` — computes line-based Myers diff with default caps (`max_lines = 20000`, `max_edits = 5000`).
  - `diff_with_limits(old_text Text, new_text Text, max_lines Int, max_edits Int) [Op] fails Error` — computes Myers diff with custom caps.
  - `unified(old_name Text, new_name Text, old_text Text, new_text Text, context_lines Int) Text fails Error` — formats a unified diff with `context_lines` context lines (`""` if identical).
  - `apply(target Text, patch Text) Text fails Error` — applies a unified diff patch to `target`, returning `TdBadPatch` or `TdConflict` on failure.
  - `error_text(e Error) Text` — formats any `textdiff.Error` as a one-line string.

- **Line endings:** a line ends at `\n`; a `\r` before it is part of the line, so a CRLF text comes back byte for byte, `TdEqual("a\r")` is what `diff` gives for `"a\r\n"`, and two texts that differ only in line endings differ in every line (for a diff without that, `.replace("\r\n", "\n")` both first). `apply` takes a patch file that was itself saved with CRLF.

- **Not supported:** Character/word-level inline diff, fuzzy/offset hunk matching (`fuzz` factor), binary diffs, git rename/mode headers.

- **Common mistakes:**
  - Passing a negative `context_lines` to `unified` (returns `Fail(TdMisuse(...))`).
  - Assuming `unified` always returns non-empty text (returns `""` when `old_text` and `new_text` are identical).
  - Diffing two completely unrelated multi-thousand-line files without raising `max_edits` (capped at `5000` by default and returns `TdTooBig`).
  - Editing a unified diff hunk without updating its `@@ -a,b +c,d @@` counts (rejected by `apply` with `TdBadPatch`).

### Examples

1. Line diff operations:
```
use textdiff

rule count_changes(old_t Text, new_t Text) Int fails textdiff.Error
    ops = textdiff.diff(old_t, new_t)?
    n = 0
    each op from ops
        when op
            textdiff.TdEqual(_) => _ = 0
            _ => n += 1
        end
    end
    Pass(n)
end

>> count_changes("a\nb\nc\n", "a\nx\nc\nd\n") == Pass(3)
```

2. Patch error handling:
```
use textdiff

rule try_patch(target Text, patch Text) Text
    when textdiff.apply(target, patch)
        Fail(e) => textdiff.error_text(e)
        Pass(out) => out
    end
end

>> try_patch("a\nb\n", "@@ -1,2 +1,2 @@\n x\n+y\n") == "conflict: context mismatch at line 1"
>> try_patch("a\nb\n", "bad") == "bad patch: unexpected line before hunk: `bad`"
```

3. Unified diff and apply with no trailing newline:
```
use textdiff

rule roundtrip_no_nl() Bool
    a = "hello\nworld"
    b = "hello\nhooah"
    p = textdiff.unified("a.txt", "b.txt", a, b, 1).or("")
    out = textdiff.apply(a, p).or("")
    out == b and p.contains("\\ No newline at end of file")
end

>> roundtrip_no_nl()
```

4. Custom size limits:
```
use textdiff

rule check_cap() Text
    when textdiff.diff_with_limits("1\n2\n3\n", "a\nb\nc\n", 4, 100)
        Pass(_) => "ok"
        Fail(e) => textdiff.error_text(e)
    end
end

>> check_cap() == "too big: changed region of 6 lines exceeds max_lines 4"
```
