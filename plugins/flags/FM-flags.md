# FM-flags

`use flags` parses command-line flags and arguments. It is pure: it takes the argument list as a `[Text]` (pass `sys.args` from `main`) and touches nothing else.

```
use flags

rule main(sys) fails Text
    spec = [flags.bool_flag("verbose", "v", "more output"), flags.int_flag("count", "n", 3, "how many"), flags.required(flags.text_flag("name", "", "", "who"))]
    if flags.wants_help(sys.args)
        sys.print(flags.usage(spec, "tool"))
        return
    end
    p = flags.parse(spec, sys.args)?
    n = flags.get_int(p, "count")?
    sys.print(f"{n} {flags.positional(p).join(" ")}")
end
```

- Declare flags with `bool_flag(name, short, help)`, `int_flag(name, short, default Int, help)`, `float_flag(name, short, default Float, help)`, `text_flag(name, short, default Text, help)`, `list_flag(name, short, help)` (repeatable, `[Text]`). `short` is one letter or `""`. `required(f)` makes parse fail when the flag is absent. A spec is a `[Flag]`.
- Names: 2+ letters, digits, `-` or `_`, not starting with a digit or `-`, not starting with `no-`. `help` and `-h` are reserved. A bad spec makes `parse` fail with `bad flag spec: ...`; `check_spec(spec)` returns that problem as Text (empty when fine).
- `parse(spec, args)` -> `Parsed fails Text`. The error is a sentence ready to print (`unknown flag --x`, `flag --count needs a value`, `flag --count expects a whole number, got 'abc'`, `missing required flag --name`, `flag --count was given more than once`).
- Accepted: `--name value`, `--name=value`, `-n value`, `-n5`, `-n=5`, switches `--verbose` / `--verbose=true|false` / `--no-verbose`, grouped short switches `-vaf` (a value flag may end the group: `-vn 8`, `-vn8`), `--` ends flags (everything after is positional), `-` alone is positional, positionals may come before, between and after flags.
- A value flag takes the next argument whatever it looks like (`--count -5` works; `-5` alone is an unknown flag, so write `--` first for negative-number positionals). Using a non-list flag twice (also `--verbose --no-verbose`) is an error; list flags collect every use in order.
- Read the result: `get_bool(p, name)`, `get_int`, `get_float`, `get_text`, `get_list` (each `fails Text`; they fail only when the name is not in the spec or the kind differs, so they are programmer mistakes: use `?`), `positional(p)` -> `[Text]`, `was_set(p, name)` -> `Bool` (true only when the flag appeared, a default does not count). Absent flags give their default (`false`, the given default, or `[]`).
- `wants_help(args)` -> true when `--help` or `-h` appears before any `--`. Check it before `parse`, so a missing required flag does not hide the help.
- `usage(spec, program)` -> aligned help Text ending in a newline; shows `<int>`/`<text>` hints, `(default: ...)`, `(required)`, `(repeatable)` and a `-h, --help` line.
- Subcommands: `command(name, help, spec)` -> `Command`; `parse_command(commands, args)` -> `Invoked fails Text` takes the first argument as the command name and parses the rest with that command's spec; `inv.command` is the name, `inv.parsed` the `Parsed` (use the same accessors). `commands_usage(commands, program)` lists the commands; for one command's flags use `usage(spec, program + " " + name)`. Flags before the command name are not supported (they are an unknown command).
- Limits in v0.1: no abbreviations of long names, no `--flag value1 value2`, no environment-variable defaults, no choices/validation hooks (check ranges yourself after `get_int`), no flags shared across all subcommands.
- Do not name a record field `values` or `keys` in your own code that you read as `p.values`: those read as the map methods (compiler quirk found while writing this plugin).
