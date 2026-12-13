# FM-log

`use log` builds structured, leveled log lines. Formatting is pure; the plugin never prints. The caller prints the returned `Text` (`sys.print([line])`) or lets `log.write` append it to a file. Capabilities come in as parameters: `clock time.Clock` (`sys.clock`) and `files fs.Files` (`sys.files`).

- `log.Level`: `Debug`, `Info`, `Warn`, `Error` (in that order). `rank(l)` -> 0..3, `level_name(l)` -> `"DEBUG"`..`"ERROR"`, `parse_level(txt)` -> `Level?` (trimmed, case-insensitive: debug, info, warn, warning, error, err).
- `log.Field(key, value)`: both `Text`. `log.Logger(min, name, fields)`; build with `log.logger(name)` (min `Info`, no fields), `with_level(lg, min)`, `with_field(lg, key, value)` (each returns a changed copy; reassign it).
- `enabled(lg, l)` -> `Bool`: `rank(l) >= rank(lg.min)`.
- `text_line(lg, l, ms, msg, extra)` -> `2026-12-13T05:40:00Z INFO name msg key=value`. The name is left out when empty; logger fields come before `extra`; newlines in `msg` become `\n` (two characters), so a record is one line. No trailing newline.
- `json_line(lg, l, ms, msg, extra)` -> `{"ts":..,"level":..,"name":..,"msg":..,<fields>}` (name only when set; every field value is a string; a field named `ts`, `level`, `name` or `msg` replaces that entry).
- Both line rules format any level given; they do not filter. Use `enabled`, or `render`/`write`, to filter.
- `quote(v)`: `v` unchanged, or double-quoted with `\" \\ \n \r \t` escaped when it is empty or has a space, tab, newline, `=`, `"` or `\`. Field keys are written as given: keep them free of spaces and `=`.
- `timestamp(ms)` -> `YYYY-MM-DDTHH:MM:SSZ` (UTC, sub-second dropped).
- `render(lg, l, clock, msg, extra, as_json)` -> `Text`: reads `clock.now_ms`; `""` when below the minimum.
- `write(files, path, lg, l, clock, msg, extra, as_json)` -> `Bool fails fs.Error`: appends the line plus `"\n"`; `false` (nothing written) when below the minimum. The parent folder must exist.
- `line_level(line)` -> `Level?` (second word of a text line); `keep_at_least(lines, min)` -> `[Text]` drops lines below `min` and lines with no readable level.
- Not in v0.1: rotation, buffering, time zones (always UTC), non-string JSON values, sinks other than a file.

```
use log

rule main(sys) fails Text
    lg = log.with_level(log.logger("app"), log.Debug)
    line = log.render(lg, log.Info, sys.clock, "started", [log.Field("port", "8080")], false)
    sys.print([line])
    _ = log.write(sys.files, "app.log", lg, log.Warn, sys.clock, "low disk", [], true).or_err("log failed")?
end
```
