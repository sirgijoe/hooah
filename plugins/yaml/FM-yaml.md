# FM-yaml

`use yaml` reads and writes a strict, safe subset of YAML 1.2. It is pure: pass the file's `Text` in (read it with `sys.files`), and get a `json.Value` back, so one set of accessors (`when`, `.as_text`, `.get`) reads JSON, TOML and YAML. **Plain scalars follow the YAML 1.2 core schema only: `no`, `NO`, `yes`, `on`, `off`, `y`, `n`, `1:30`, `1_000`, `0b1` and dates stay `Text`** (the Norway problem cannot happen). Checked against hand-written cases modelled on the yaml-test-suite categories, not yet against the official suite.

```
use yaml

rule load(txt Text) json.Value fails Text
    when yaml.parse(txt)
        Pass(v) => return Pass(v)
        Fail(e) => return Fail(f"config.yaml:{yaml.message(e)}")
    end
end
// typed read: cfg = json.parse<Config>(json.emit(v)).or_err("wrong shape")?
```

- `parse(txt)` -> `json.Value fails yaml.Error`: exactly one document (a leading `---` and trailing `...` are fine; empty or comment-only text is `json.Null`; a second document is an error). `parse_all(txt)` -> `[json.Value] fails yaml.Error`: a `---` stream (empty text gives `[]`). `emit(v)` -> `Text` (cannot fail). `message(e)` -> `line:col: what is wrong; what to write`; put the path and a colon in front. Lines and columns start at 1 and count characters; a tab counts 1.
- `yaml.Error`: `Syntax(line, col, msg)`, `Unsupported(line, col, what)`, `Duplicate(line, col, key)`, `OutOfRange(line, col, what)`, `TooLarge(line, col, what)`. Every failure is a typed `Fail`, never a fault.
- Supported: block mappings and sequences (including `- name: a` then `  port: 1`, `- - a`, and a sequence at its key's indent), flow `[a, b]` and `{a: 1}` (nested, may span lines, trailing comma; every JSON text parses to the same value), plain, `'single'` and `"double"` (all YAML escapes except `\0`) scalars on one line, block scalars `|` and `>` with `-`, `+` and an indent digit, comments, `%YAML 1.2`, multi-document streams. LF and CRLF line ends and a leading BOM are fine. A bare CR, other control characters and tabs as indentation are errors.
- Scalar typing: null `~ null Null NULL` or empty; bool `true True TRUE false False FALSE`; int decimal (`+`/`-` allowed), `0o17`, `0xFF`; float `1.5 .5 5. 1e3 -2.5E-3`; everything else and everything quoted is `Text`. Keys are always `Text`, exactly as written (`on:` is `"on"`, `1:` is `"1"`, `"": x` is allowed).
- Errors worth knowing: a decimal with a leading zero (`0644`, `007`) is a `Syntax` error (quote it, or write `0o644`); an integer or float outside the 64-bit range is `OutOfRange`; a duplicate key (also `a` and `"a"`) is `Duplicate`; `.inf` and `.nan` are `Unsupported` (no Hooah Float holds them; quote them).
- `Unsupported` (with a hint in the message): anchors `&x`, aliases `*x`, merge keys `<<`, tags `!x` and `%TAG`, complex keys (`? `, a list or map as key), multi-line plain and quoted scalars (use `|` or `>`), `[a: 1]` single pairs inside `[ ]`, plain scalars starting with `@` or a backtick, `%YAML` other than 1.2. An anchor-heavy file such as a "billion laughs" file fails at its first `&`.
- Block scalars: the last line break of the text is assumed present (`a: |` with `  x` at the very end of the text is `"x\n"`); a whitespace-only line with more spaces than the block indent keeps the extra spaces.
- Order: map keys keep file order (`==` on maps ignores it). Comments are dropped on parse and never written, so a program that rewrites a user's file loses them.
- `emit(v)`: block style, two spaces per level, `- ` lists indented under their key, `[]` and `{}` for empty collections, one trailing newline. Text is written plain only when it cannot be read as anything else (letters, digits and a few signs; no leading or trailing space; not a null, bool or number form; not starting with `-`, `?`, `:` or an indicator); otherwise double-quoted. Multi-line text is double-quoted with `\n`, never a block scalar; non-ASCII text is quoted but written as is. Law: `parse(emit(v)) == v` and `emit(parse(emit(v))) == emit(v)`. `emit` does not enforce the depth limit (it cannot fail); a value nested more than about 100,000 levels may overflow the stack.
- Limits: `MAX_DEPTH` 100 (block levels and flow brackets together, error `TooLarge`) and `MAX_CHARS` 4,000,000 (checked before scanning, `TooLarge 1:1`). Time is linear: about 3 s per megabyte. For long inputs build the text with a list and `.join`, not `+` in a loop.
- Flow collections inside a block value are read leniently about indentation (a closing bracket at column 0 is accepted).
- Not in v0.1: anchors and aliases, tags, multi-line plain and quoted scalars (first candidate for v0.2), comment-preserving edit, `emit` of a stream (write `docs.map(yaml.emit).join("---\n")`), a typed `parse<T>` (use the `json.parse<T>(json.emit(v))` line above).
- Do not name a record field `keys` or `values` in your own code that you read as `p.keys` (compiler quirk).
