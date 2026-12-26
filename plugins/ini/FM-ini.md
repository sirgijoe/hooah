# FM-ini

`use ini` reads and writes INI text. It is pure: the caller reads the file (`sys.files.read(p)`) and passes the `Text` in. There is no INI standard, so this plugin defines one strict dialect and rejects the rest with a typed error instead of guessing.

```
use ini

data Server
    host Text
    port Text
end
data Config
    name Text
    server Server
end

rule load(files fs.Read, p Text) Config fails Text
    txt = files.read(p).or_err(f"cannot read {p}")?
    when ini.parse(txt)
        Pass(v) => return Pass(json.parse<Config>(json.emit(v)).or_err(f"{p}: wrong shape")?)
        Fail(e) => return Fail(f"{p}:{ini.message(e)}")
    end
end
```

## API

- `parse(txt Text)` -> `json.Value fails ini.Error`. The result is a `json.Map`: a key before the first header is a `json.Text`; a `[section]` is a `json.Map` of `json.Text`. This is the shape the same file has as TOML, so `cfg.get("server")?.get("port")?.as_text` works on both. Key order is document order; `==` on maps ignores order.
- `emit(doc json.Value)` -> `Text fails ini.Error`. Accepts a top-level map of Text/Int/Float/Bool values and of maps of those (one level). Writes global keys, a blank line, then `[section]` blocks separated by blank lines. A value is quoted only when plain text would not read back (leading or trailing space, starts with `"` or `'`, contains a newline, CR or tab). An empty value is written `key =`. Int, Float and Bool are written as their text, so they read back as Text (lossy by design). Null, lists, nested sections, a non-map top level and keys or names that cannot read back give `CannotEmit(path, why)`.
- `message(e ini.Error)` -> `Text`: `<line>:<col>: <what is wrong>; <what to write>`; put the file name and a colon in front for the usual `config.ini:3:9: ...`. `CannotEmit` reads `cannot write INI at <path>: <why>`.
- `choice Error`: `Syntax(line, col, msg)`, `Duplicate(line, col, key)`, `TooLarge(line, col, what)`, `CannotEmit(path, why)`. Lines and columns start at 1; a column counts characters, a tab counts 1. Match arms need the module prefix: `ini.Syntax(l, c, m) => ...`.
- Constants `MAX_CHARS = 4000000` and `MAX_DEPTH = 100` (INI has one level of sections, so only `MAX_CHARS` is enforced).

## The dialect

Accepted:
- `[section]`: the name is any text without `]`, trimmed, not empty (`[a.b]` is just the name `a.b`).
- `key = value`: split at the first `=`, both sides trimmed; `key =` is the empty text; the value may contain `=`.
- Global keys before the first header.
- Full-line comments starting with `;` or `#` (after optional spaces), and blank lines.
- A value wholly inside `"..."`: quotes removed, escapes `\\ \" \n \r \t`.
- A list of quoted strings, `"a";"b"` (no spaces around `;`): the value is the whole text as written, quotes included.
- A leading BOM; LF and CRLF line ends.
- Every value is `Text`. The program converts (`Int(s)`, `Float(s)`). Nothing is typed by guess (`yes`, `1`, `on` stay Text).
- Names are case-sensitive (the Windows INI API is not).

Rejected (a typed `Fail` naming line and column, never a fault):
- `key: value` (only `=` separates; `:` appears in paths and URLs).
- Any line that is not a header, a pair, a comment or blank (this includes continuation lines).
- A duplicate key in one section (`Duplicate`); a section header used twice; a global key named like a section.
- A bare CR inside a line; text after `]`; an empty key or section name.
- Single-quoted values (`'x'`), any escape other than the five above, an unclosed quote, and text after the closing quote.

Kept as written, on purpose: inline comments (`a = b ; c` is the value `b ; c`, since dialects disagree and cutting corrupts colours and URLs), `%(name)s` (no interpolation), backslashes in plain values (`C:\dir`).

## Limits and notes in v0.1

- Input longer than `MAX_CHARS` characters fails at once with `TooLarge(1, 1, ..)`. Input must be valid UTF-8 without NUL (the caller's `Text` already is).
- Comments are dropped on parse and never written: a parse-edit-emit cycle loses them.
- One level of sections only; no lists (write one key per item or join them yourself).
- Laws tested: `parse(emit(v)) == v` for any map of Text, and `emit(parse(emit(v))) == emit(v)`.
- A 100,000-key file parses in seconds; each line is scanned once.
- Do not name a record field `keys` or `values` in your own code that you read as `p.keys`: those read as map methods.
