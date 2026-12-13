# FM-toml

`use toml` reads and writes TOML 1.0. It is pure (no capability): the caller reads the file with `sys.files` and passes the `Text`.

```
use toml

data Config
    port Int
    name Text
end

rule load(files fs.Read, p Text) Config fails Text
    txt = files.read(p).or_err(f"cannot read {p}")?
    when toml.parse(txt)
        Pass(v) => return Pass(json.parse<Config>(json.emit(v)).or_err(f"{p}: wrong shape")?)
        Fail(e) => return Fail(f"{p}:{toml.message(e)}")
    end
end
```

- `toml.parse(txt)` -> `json.Value fails toml.Error`. The result is always a `json.Map`. Read it with `when v` (`json.Map(m) =>`), `.as_map` / `.as_int` / `.as_text` ..., and `v.get("server")?.get("port")?.as_int` (see the `json` line in the core FM). For a typed record use `json.parse<T>(json.emit(v))`: a wrong field is a `json.Error` naming the field path.
- `toml.emit(doc)` -> `Text fails toml.Error`. `doc` must be a `json.Map` with no `json.Null` anywhere. One canonical form: plain values first, then `[table]` sections, then `[[array of tables]]` (a non-empty list of only maps); a map inside a mixed or nested list is written inline `{k = v}`; strings are always `"basic"` with escapes; keys are bare when they can be, else quoted. Table order is parse order, with plain values before sub-tables. `parse(emit(v)) == v` for every value emit accepts.
- `toml.message(e)` -> `Text`: `<line>:<col>: <what is wrong>`, so `f"{path}:{toml.message(e)}"` gives `config.toml:3:9: ...`. Line and column start at 1 and count characters (a tab is 1). `CannotEmit` has no position: `cannot write TOML at servers[2].name: null has no TOML form; remove the key`.
- `toml.Error` variants (match them as `toml.Syntax(line, col, msg)` ...): `Syntax` (not TOML), `Unsupported(line, col, what)` (valid TOML this plugin refuses), `Duplicate(line, col, key)` (key or table defined twice; `key` is the dotted name), `OutOfRange(line, col, what)` (integer or float too big, impossible date or time), `TooLarge(line, col, what)` (over the limits), `CannotEmit(path, why)`. A bad input is always a `Fail`, never a fault.
- Data model: integers are `json.Int`, floats `json.Float` (`-0.0` reads as `0.0`), booleans `json.Bool`, strings `json.Text`, arrays `json.List` (mixed kinds allowed), tables and inline tables `json.Map`, in document order (`==` on maps ignores order). The four date and time kinds are `json.Text` in RFC 3339 form, told apart by shape: `1979-05-27T07:32:00Z`, `1979-05-27T07:32:00-07:00`, `1979-05-27T07:32:00` (local), `1979-05-27`, `07:32:00`. A space or lower-case `t` between date and time becomes `T`, `z` becomes `Z`, a fraction is kept as written. Dates are checked (month, day with leap years, hour 0-23, minute and second 0-59, offset up to 23:59). `dates.parse_datetime` takes the offset forms; it does not take fractions yet.
- Everything in the TOML 1.0 syntax is read: comments, bare/quoted/dotted keys, basic and literal strings with the multi-line forms and every escape (`\uXXXX`, `\UXXXXXXXX`), integers in decimal, `0x`, `0o`, `0b` with `_`, floats with fraction, exponent and `_`, booleans, dates, arrays (multi-line, trailing comma), inline tables, tables and arrays of tables. Every redefinition rule is enforced: a table or key defined twice, a dotted key reopening a table made by a `[header]`, extending an inline table or a static array with `[[x]]`, a key used as both value and table. Duplicate keys are an error, never last-wins.
- Departures from the spec, all errors with a hint: `inf` and `nan` are `Unsupported` (a Hooah `Float` cannot hold them; write the value as a string); `\u0000` is `Unsupported` (Hooah `Text` cannot hold NUL); integers outside 64 bits and floats that overflow are `OutOfRange`; TOML 1.1 drafts (`\e`, `\xHH`, newlines or a trailing comma inside an inline table, times without seconds) are refused. A leading BOM is skipped. CRLF is read as LF (also inside multi-line strings); a bare CR, any other control character (except tab) and DEL are errors.
- Lossy by design: comments are dropped, so a program that rewrites a user's file loses them. A date read from a file is `Text`, so `emit` writes it back as a quoted string. `emit` of a float uses the shortest text that reads back equal (`0.1`, `1e+23`).
- Limits: `toml.MAX_CHARS` = 4,000,000 characters (checked first, `TooLarge(1, 1, ..)`), `toml.MAX_DEPTH` = 100 for array and inline-table nesting, header and dotted-key parts, and table nesting; emit refuses a value nested deeper. Time is linear in the input: about 4 microseconds per array item, 100,000 keys in a table take a few seconds, a 4,000,000-character input needs about 400 MB at most. Each `hua build` that uses toml compiles about 1,100 lines.
- Not provided: comment-preserving edit, `parse<T>` (use the `json.parse<T>(json.emit(v))` line above), reading a file (the caller holds `sys.files`).
- Do not name a record field `keys` or `values` (compiler quirk); a rule that updates a big record must reassign it (`s = f(s)`), not wrap it in `Pass(s)`, or each call copies it.
