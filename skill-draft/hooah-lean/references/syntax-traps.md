# Syntax traps (fallback only; not required reading)

Only where Hooah differs from Python/Rust. Verified against `docs\FM.md` 2026-12-11. For anything else use `fm <topic>`.

- Blocks close with explicit `end` (rule, data, choice, if, while, each, when). No indentation rule, no braces.
- Comments: `//` only. `#` and `--` are errors.
- `if` is a statement, not a value: assign inside each branch.
- `n // 2` is a comment, not division. Integer division is `n div 2`. `/` always returns Float.
- No quotes inside `f"{...}"`: bind the value to a variable first.
- Several calls with side effects in one expression: bind each to a variable first (see open-bugs #7).
- No exponent literals: `1e3` is an error; write `1000.0`. Only escapes: `\n \r \t \$ \" \\`.
- List/map literals hold one type; `[1, "a"]` is an error (use a `data` record).
- Properties take no parentheses: `s.trim`, `s.words`. But `xs.pop()`, `xs.get(i)`.
- `.remove(key)` is for maps; `.remove_at(i)` for lists. `.add`, `.pop`, `.remove_at` mutate: call on a variable, not on a call result.
- Collections copy on write: a helper must return the changed list and the caller reassigns (`xs = add_one(xs)`).
- A variable keeps one type; loop variables and `when` names must not reuse a name in scope.
- A rule returning a value must end in a value on every path (`if` needs `else`; a last `when` covers all cases or ends in `_`).
- Fallible rules: `rule f(...) T fails E`; end with `Pass(x)` or `Fail(e)`, never a bare value. Propagate with `?`.
- Options: `Hold(x)` / `Absent`; unwrap with `.or(default)` or `.ok_or(err)`.
- Every `when` arm needs `=>`, even with a multi-line body: `Pass(text) =>` then the indented body, then the next arm, then one `end`. Without it the compiler says "expected `=>` after `when` pattern" (seen in eval).
- Map and list literals hold ONE value type: `{"n": 3, "name": "x"}` fails ("map values must all have the same type"). Use a `data` record for mixed fields (seen in eval).
- Patterns do not nest: `Pass(v)` then `when v`, not `Pass(Happy)`.
- `>> (args) == expected` is the only short test form; for `.is_fail` or fields name the rule: `>> f(args).is_fail`.
- Mod: `%` keeps the dividend's sign.
- A record field named `keys` may collide with the map `.keys` accessor; use another name.
- Float division by zero faults (R802); integer overflow faults (R801).
