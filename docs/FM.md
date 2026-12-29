# Hooah Field Manual (Compiler-Verified)

<!-- `hua fm FILE` prints Core plus chunks matched approximately by tokens in the file (an unrelated chunk can appear). A chunk runs from its `<!-- chunk: name -->` line to the next one; the marker lines are not printed. Every chunk but the two Core ones has `<!-- brief: text -->` lines (several lines are joined) that `hua fm --brief` prints for it; tools/fm_audit fails a chunk without one. Each chunk has one `<!-- desc: name text -->` line below (at most 50 characters) that `hua fm --list` prints after its size. `hua fm --brief` on its own prints the core only; the brief lines of other chunks are printed after it when chunks are selected (`hua fm <file> --brief`, `hua fm --brief --topic a,b`, and `hua context`). HUA_FM_FULL=1 loads whole sections. The names are read by compiler/src/devtools.hua; tools/fm_audit checks that they match. -->
<!-- desc: core_brief core syntax, types, traps -->
<!-- desc: core_notes edge rules: exits, side effects -->
<!-- desc: data records and choices -->
<!-- desc: when pattern matching -->
<!-- desc: use multi-file modules -->
<!-- desc: result fails, Pass/Fail, ?, T? -->
<!-- desc: defer close handles on every exit, leak warning -->
<!-- desc: lists index, slice, add, pop, sort, copy -->
<!-- desc: round Float rounding -->
<!-- desc: peritem map, keep, any, all, fold -->
<!-- desc: rulevalues rules as values, callbacks -->
<!-- desc: inline x => e, captured copies, action(..) -->
<!-- desc: cell Cell<T>: one shared value that changes -->
<!-- desc: sorting sort keys, desc, stable -->
<!-- desc: maps maps {K: V}: get, remove, order -->
<!-- desc: sets sets {T}: add, in, union, order -->
<!-- desc: bytes Bytes, base64 -->
<!-- desc: buffer Buffer: bytes changed in place, int16_le.. -->
<!-- desc: text Text methods, slices, split, join -->
<!-- desc: io print, stdin, env -->
<!-- desc: appdir program folder -->
<!-- desc: fs read, write, list files -->
<!-- desc: fsstream read large files -->
<!-- desc: path join, name, stem, ext, parent -->
<!-- desc: time clock, sleep, timestamps -->
<!-- desc: rand random numbers -->
<!-- desc: json JSON emit and parse -->
<!-- desc: csv CSV parse, emit -->
<!-- desc: regex regular expressions -->
<!-- desc: http HTTP client, errors, streams -->
<!-- desc: proc run programs, pipes -->
<!-- desc: net TCP and UDP -->
<!-- desc: local sockets, named pipes -->
<!-- desc: signal Ctrl-C, SIGTERM -->
<!-- desc: event one wait: window, sockets, programs, timers -->
<!-- desc: dialogs open, save and folder dialogs -->
<!-- desc: hash SHA, HMAC -->
<!-- desc: math math: pow, sqrt, trig, clamp -->
<!-- desc: bits bitwise ops -->
<!-- desc: ai typed model replies -->
<!-- desc: gzip gzip pack, unpack -->
<!-- desc: env environment variables -->
<!-- desc: keyring the secret store: sys.secrets -->
<!-- desc: sound play, record, MIDI -->
<!-- desc: ui windows, drawing, events -->
<!-- desc: commands hua commands, flags -->
<!-- desc: tools outline, context, impact, patch -->
<!-- desc: native native C plugins -->
<!-- desc: history sqlite, older notes -->

## FM Core (Always Loaded)
<!-- chunk: core_brief -->
- **Syntax & Blocks:**
  - `rule name(x Int, y Text) Text ... end` (omit return for `Nothing`; `fails E` for fallible). Entry: `rule main(sys)` or `fails Text` (`sys.args[0]`, `sys.print`, `sys.warn`, `sys.exit(n)`, `Pass(Nothing)`).
  - `data Item ... end`, `choice Status ... end`, top-level `UPPER = value`, leading `_` = file-private.
  - Multi-file: `use util` loads util.hua from the nearest `hua.toml` folder, or the entry folder if none exists. Call `util.rule(...)`, `util.CONST`.
  - `end` closes `rule`, `data`, `choice`, `if`/`else if`/`else`, `while`, `each`, `when`. Statements end at newlines; lines continue in `()`, `[]`, `{}`.
  - Comments: `//` only (`#` and `--` are errors; `a // b` is rejected: use `a div b`).
- **Types & Values:**
  - `Int` (64-bit), `Float` (64-bit), `Bool` (`true`/`false`), `Text`, `Nothing`, `[T]`, `{K: V}`, `{T}` (set), `T?`, `T fails E`.
  - `/` ALWAYS returns `Float`; use `div` for integer division. `%` keeps dividend sign. Hex `0xff`. No exponent literals (`1e3` -> `1000.0`).
  - `Int` assigned to `Float` converts; a variable keeps one type. Empty `[]`, `{}`, `Absent` need a first store or `[T]()` / `{K: V}()`.
  - Text: `+` or `f"...{expr}..."`. Conversions: `Text(v)`, `Float(n)`, `Int(s)` -> `Int?`, `Float(s)` -> `Float?`.
- **Control Flow & Traps:**
  - `if` is a statement, not a value. Value-returning rules must return on every path.
  - `fails E` rules return `Pass(v)` or `Fail(e)` (never bare `T`); propagate with `?`.
  - `each x from xs ... end`, `each i from 0..n ... end` (`n` excluded; `xs[a..b]` excludes `b`). No shadowing in `each`/`when`.
  - `return x` exits early; `break`/`continue` in loops; `defer f(x)`; Bool: `and` `or` `not`.
  - Properties have no `()` (`s.trim`, `xs.len`). `.remove(k)` is for maps; `.remove_at(i)` for lists. `.pop()` gives `T?` (`xs.pop().or(d)`). In-place `.add`/`.pop`/`.remove_at` only on a variable, field or item.
  - Bind side-effect calls (`v = xs.pop()`) first.
  - Inline rules: `xs.keep(x => x > n)`, `.map`, `.any`, `.all`, `xs.fold(0, (a, x) => a + x)`.
  - Helpers take capabilities (`fs.Files`, `io.Out`), never `sys`. Tests: `>> expr` or `>> (args) == expected` above `rule`. Tools (`hua help`): `outline`, `context`, `impact`, `slice`, `deps`, `search`, `status`, `new`, `diagnose`, `patch`, `rename`, `check`, `test`, `fm`.
<!-- chunk: core_notes -->
- **Core Details & Edge Rules:**
  - `main` returns `Nothing` (code 0; `Fail` -> stderr, code 1; a `fails` `main` returns `Pass(Nothing)` on success). `sys.args[0]` is the first user arg. `sys.exit(n)` ends at once (`Int` 0..255, else fault R814; `main` only).
  - A call with a side effect (`.pop()`, `.add(..)`, `.remove_at(..)`, `.remove(..)`, a call that uses `sys.out`, `rng` or another capability) next to another part of the same expression that uses what it changes, or that has a side effect of its own in a map literal, range, slice, index or assignment target, is an error: "bind the call to a variable first" (`v = xs.pop()` on its own line, then use `v`). `f"{xs.pop()}{xs.pop()}"` and `a() + b()` run left to right.
  - A rule that returns a value must end in a value on every path: an `if` without `else`, a loop, or a literal `when` with no `_` arm as the last statement is an error. When the last statement is a `when`, it must cover every variant (or `Hold` and `Absent`, `Pass` and `Fail`, `true` and `false`), also inside nested patterns, or end in `_`.
  - A rule with `fails E` must return `Pass(value)` or `Fail(e)` (never bare `T`, but `Nothing` rules may just `return`); `Pass`/`Fail` in a rule without `fails` is an error.
  - Lists, maps and records copy on assignment: after `b = a` and `b.add(3)`, `a` is unchanged.
  - Names are ASCII only; in strings the only escapes are `\n \r \t \$ \" \\ \u{HEX}` (`\$` is a literal `$`; `\u{1F600}` is 1 to 6 hex digits, not 0, D800..DFFF or above 10FFFF), any other `\x` is an error. `_` between digits is ignored (`1_000_000`). A `//` comment after a value is an error when all of it is code with names of the file (`slot // RESOURCES * 3600`, `n // 2`): "`//` starts a comment, so `RESOURCES * 3600` is dropped; for integer division write `div`, ..". In a remark add a word: `// that is w * h`. An `Int` literal beside Floats must be exactly representable as a Float (`9007199254740993` is an error, `9007199254740994` is not). A constant `Int` expression that does not fit in 64 bits (`4000000000 * 4000000000`) is an error when checking. A list or map literal holds one type (`[1, "a"]` is an error; use a `data` record), except a literal passed directly to `json.emit`.
  - `Int(s)` / `Float(s)` are strict: leading spaces, hex, `inf` and `nan` give `Absent` (`Int(s)` also on overflow). Float division by zero is a fault (R802). `Int` `+` `-` `*` that overflows is fault R801, never a wrap. An empty `[]`, `{}` or `Absent` takes its type from the first thing stored in it (`xs.add(e)`, `xs[i] = e`, `m[k] += d`, `xs.concat(list)`, `xs = call()`, `b = Hold(e)`); a name still open at the end of its block is an error ("cannot tell what `xs` holds": write `xs = [Int]()`), so R813 can only come from untyped JSON. An `Int` and a `Float` are equal only when they are exactly the same number.
  - Built-in methods are checked for argument count and types (`"abc".trim(1, 2)` is an error). A mixed Int and Float list or map literal is one `Float` collection (`[1, 2.5]` is `[1.0, 2.5]`).
  - `each i from 0..n` (the end is excluded: `0..3` gives 0, 1, 2; `xs[a..b]` also stops before `b`). `return x` leaves a rule early; `break` and `continue` work inside `while` and `each`.
  - `>>` examples are optional per rule; `hua check`/`build` type-check them (an error says "in a `>>` example") without running; `hua test`, `diagnose` and `patch` run them. Only `== expected` is valid in short `>> (args)` form (for a `fails` rule write `== Pass(v)` or `== Fail(e)`); to check `.is_fail` or fields, name the rule: `>> f(args).is_fail`. Running `hua test entry.hua` runs tests in the entry file and every `use`d module; `hua test <folder>` runs each listed file's examples once (`--recursive` adds subfolders).
  - Rounding ties go away from zero, not to even: `2.5.round(0)` is `3.0`, `(-2.5).round(0)` is `-3.0`.
  - `xs.map(rule)`, `.keep`, `.any`, `.all`, `.sorted` and `.fold` take an inline rule (`x => x * 2`), the NAME of a one-parameter rule (`double`) or a variable, parameter or field that holds one.
  - Lists `[T]`: `.len`, `.is_empty`, `.add(x)` (mutates in place), `.remove_at(i)` -> `T`, `.pop()` -> `T?` (`Absent` when empty: `xs.pop().or(d)`), `.get(i)` -> `T?`, `.first` / `.last` / `.min` / `.max` -> `T?`, `.sum`, `.unique`, `.reversed`, `.concat(other)`, `.count(x)`, `.index_of(x)` -> `Int?`, `xs[a..b]`, `x in xs`.
  - Option `T?`: wrap with `Hold(x)` or `Absent`. Unwrap with `.or(default)` or `.ok_or(err)` (turns `T?` into `T fails E`).
  - Comparison chains use only `<`/`<=` or only `>`/`>=`; `==`/`!=` between unrelated types is an error. Constants call no rules; `desc` is reserved; `+=` does not work on lists/maps (use `.add` / `.concat`).

## FM Data & Choice
<!-- chunk: data -->
<!-- brief: - `data`/`choice`: positional `Item("a", 1)` is standard; named `User(first_name: a, last_name: b)` (any order; all positional or all named, no mixing) for 2+ same-type fields. Copy-on-write values: return a changed parameter; capabilities mutate shared state. -->
- Every type name written in a field, parameter or result must exist (`Strng` is an error and names the closest type). A record has only its own fields (`p.len` is an error); a field may be called `keys` or `values`, also across modules. Complete declaration:
```
data Item
    name Text
    qty Int
end
choice Kind
    Empty
    Tagged(label Text)
end
rule show_item(it Item, k Kind) Text
    when k
        Empty => f"{it.name}:{it.qty}"
        Tagged(lbl) => f"{lbl}:{it.name}"
    end
end
```
- A record, choice, list or map that holds a capability (`io.Out`, `fs.Files`, ...) at any depth is treated as one: `==`, `<`, `in`, `.unique`, `.sorted`, a map key, `json.emit` and `json.parse<T>` refuse it, and a per-item rule cannot take it. Use a plain field (`a.name == b.name`, `xs.sorted(.name)`), or a loop. `x == Absent`, `xs == []` and `s == Idle` (a variant without fields) stay legal.
- Construct records positionally as the standard form: `Item("mug", 2)`. Use the named form (`User(first_name: a, last_name: b)`) when a record has two or more fields of the same type. Named arguments may come in any order (`Item(qty: 2, name: "mug")`), and the same rules apply to `choice` variant constructors (`Rect(h: 3.0, w: 2.0)`). A constructor call must be **all positional or all named** (mixing positional and named arguments is an error). Wrong field names report `data \`Type\` has no field \`x\`` (`variant \`V\` has no value named \`x\`` on variants); duplicate field names report `` \`Type\` gets field \`x\` twice ``. Optional fields `[T]?`, `{K: V}?` work normally. Copy-on-write value semantics isolate mutations on copied `data`/`[T]`/`{K: V}` values — helpers that transform a collection must return it and callers must reassign (`xs = add_one(xs)`). A change of a parameter that nobody can see is an error: the rule does not read it again (`t.n += 1` and then only `t.name`), or it reads it but has no capability, and the call drops the result (`_ = count(t)`). `t.n += 1` that the rule reads back without returning `t` is a warning. The same holds for an `each` item, a name a `when` arm binds and a local taken from a place (`first = xs[0]`, `it = m.get(k).or(d)`): `each a from accts` with only `a.balance += 5` is an error; write `accts[i].balance += 5` (`each i from 0..accts.len`), `m[k].n += 1`, or use the changed copy (`out.add(a)`, `xs[0] = first`). Capability handles (`io.Out`, `fs.Files`, `rand.Source`, `http.Client`, `proc.Runner`) are the exception and mutate shared state.
- `Text(v)`, f-strings and `out.print` show a payload variant by position (`Gray(4)`); `json.emit` writes `{"Gray":{"level":4}}`.
<!-- chunk: when -->
<!-- brief: - `when x ... end`: `Pat => expr` or indented block; `Info => ...`, `Blocked(why) => ...`, literals, nested `Pass(Dot)`, `_ => ...` last. -->
- Pattern match with `when x ... end`: `Pat => expr`, or a multi-line arm: `Pat =>`, then indented statements:
  - `Info => ...`, `Blocked(why) => ...`, `"a" => ...`, `1 => ...`, catch-all `_ => ...` (last). `return x` works inside an arm.
  - Several patterns share an arm: `1, 2 => ...`, `Dot, Line => ...` (no names). `0..10 => ...` matches 0 to 9; overlapping an earlier range is an error.
  - Patterns nest: `Pass(Hold(Item(n, 0))) => ...`, `Fail(fs.NotFound(_)), Fail(fs.Denied(_)) => ...`. A place holds a name, `_` or a pattern (no range). A bare variant of the file is that variant; any other bare name binds.
- A variant of another module is written with it (`toml.OutOfRange(l, c, w) =>`; two modules may share a name); a bare name is the file's own. Arms must be real cases of the value (a variant, `Pass`/`Fail`/`Hold`/`Absent`, `true`/`false`, an Int/Text literal) or `_`; a misspelt, duplicate or Float arm, one that can never run, or an empty `when` is an error. "no arm for `Pass(Sad)`" names a value you missed.
- An arm that does nothing is `Fail(_) => Nothing`.
<!-- chunk: use -->
<!-- brief: - Multi-file modules: `use helper` loads helper.hua (`helper.Item`, `helper.rule_name(...)`); leading `_` is private. Folders: empty `hua.toml` marks root; `use a.b` loads `a/b.hua` (`b.rule(...)`); `use a.b as c` renames it; bare `use pf` is root `pf.hua`. -->
- Multi-file modules: place `use helper` at the top of the file; reference imported items as `helper.Item`, `helper.rule_name(...)`, `helper.CONST`. Leading `_` keeps items file-private. Folders: an empty `hua.toml` marks the module root; `use fishing.plan` loads `fishing/plan.hua` under it and is called `plan.rule(...)`; `use fishing.setup as fishing_setup` names it yourself (same name in every file); a bare `use pf` is `pf.hua` in the root, never the file's own folder.

## FM Errors & Options
<!-- chunk: result -->
<!-- brief: - `T fails E`: `Pass(x)` / `Fail(e)` / `?` to propagate; `.or(default)`, `.ok_or(e)` (`T?` -> `T fails E`), `.or_err(msg)`, `.is_pass`/`.is_fail`/`.is_hold`/`.is_absent`. -->
- Result `T fails E`: wrap with `Pass(x)` or `Fail(e)`. Propagate early with `?` (`v = fallible()?` or `fallible().or_err("msg")?`); `?` is only valid in a rule that `fails` or returns an Option, and `?` on an Option inside a `fails E` rule needs `.ok_or(e)?`. `x.or_err(err)` -> `T fails E` is for a Result only; on an Option it is an error (use `.ok_or(e)?`); an unknown function on a std module (`hash.nope(..)`) is an error.
- `.or(default)` on a Result: the default must be a value of its `T` (`count(s).or("zero")` for `Int fails Text` is an error). `in` needs a list, map, set or Text on the right and an item of that type on the left (a `json.Value` never fits).
- Predicates: `.is_pass`, `.is_fail`, `.is_hold`, `.is_absent`.
- To read the error text of a failed call, use `when r` with `Pass(v) =>` and `Fail(e) =>` arms; there is no `.err` accessor.
- An Option or a Result has only `.or(d)`, `.ok_or(e)` (Option only), `.or_err(e)` (Result only) and `.is_pass`/`.is_fail`/`.is_hold`/`.is_absent`; take the value out (`?`, `.or(d)`, `when`) before `.len`, `.add`, `each`, `[i]`, `[a..b]` or `in` (`m.get(k).len` is an error).
- Where `T?` is expected (argument, field, variable, list item, map value, result) a bare `T` is an error: write `Hold(x)` or `Absent`. `xs = [Absent]` and `m = {"a": Absent}` hold optionals from the start (`xs.add(Hold(5))`), and `Absent` does not fit a `T`.
- Option `T?`: `Hold(x)` or `Absent`; unwrap with `x.or(default)` -> `T`, `x.ok_or(err)` -> `T fails E`, or `when v` with `Hold(x) =>` and `Absent =>` arms (aliases: `fm --topic fails`, `errors`, `optional`, `option`).
- A call that can fail may not be dropped as a bare statement; use `v = call()?`, a `when`, or `_ = call()` to ignore it on purpose. `.ok_or(e)?` / `.or_err(e)?` need `e` to match the rule's `fails` type.
- `a.or(d)` evaluates `d` only when `a` is Absent/failed, on an Option and a Result alike (`d` may be `?`)
- a variable that holds `T` cannot be assigned a `T fails E` result (take the value out first: `x = call()?` or `x = call().or(d)`)
- A local `choice Error` and a module's `Error` are different types (a module's types read `mod.Type` in messages and in `?`, `==` and argument checks; breaking: code that leaned on the bare name matching now needs `.or_err(..)` or a `when`).
<!-- chunk: defer -->
<!-- brief: - `defer files.close(id)` right after the open: the call runs when its block ends (last value, `return`, `?`, `break`, `continue`, end of a loop turn), last `defer` first; receiver and arguments are copied at the `defer` line; one call, no `?`, never the last line of its block; `check` warns when the call can fail, `defer _ = f(x)` ignores the failure on purpose; not run on a fault or `sys.exit`. `check` warns when an id from `files.open`, `runner.start`/`start_rw`, `n.connect`/`listen`/`accept`/`udp_bind`, `client.stream`, `jobs.copy` or `u.win_open` can leave its block open. -->
- `defer <call>` runs the call when the block it is written in ends, on every way out: the last line, `return`, a `?` that fails, `break`, `continue` and the end of each loop turn. Several run last-first, after the value being returned was computed. Put it right after the open:
```hooah
rule first_line(files fs.Files, path Text) Text fails fs.Error
    id = files.open(path)?
    defer files.close(id)
    line = files.read_line(id)?
    Pass(line.or(""))
end

>> first_line(fs.fake({"a.txt": "one\ntwo\n"}), "a.txt") == Pass("one")
```
- What follows `defer` is one call that does something: a method of a capability or a rule of the program (`defer say(out, "done")`). Its receiver and arguments are evaluated on the `defer` line, as copies; a later change to the variable does not reach it. No `?`; its result is dropped, and so is its failure: `check` warns when the call can fail (`files.remove`, `sqlite.close`, a rule that `fails`). If the failure matters, call it without `defer` and handle it; to ignore it on purpose write `defer _ = files.remove(tmp)` (an error when the call cannot fail). In an `if`, a `when` arm or a loop body it belongs to that block, not to the rule. A `defer` on the last line of any block (`if`, `else`, a loop turn, a `when` arm, a rule body) is an error: it would run at once, so the handle would close before it is used. Put it on the line after `id = ...`.
- A fault (`R8xx`) and `sys.exit(n)` run no deferred call; the system closes the handles. Under `hua test` and `--fuzz` the harness closes what a faulting example left open.
- A rule that calls itself under a pending `defer` is an ordinary call, not a loop, so a deep recursion can reach the depth limit; `check` warns.
- The leak warning: an id from `files.open`, `runner.start`, `runner.start_rw`, `n.connect`, `n.listen`, `n.accept`, `n.udp_bind`, `client.stream`, `jobs.copy` or `u.win_open` must be closed, deferred, returned or stored (a list, a map, a record, a rule that closes or keeps it) on every path out of its block; the warning names the line that opens it and the exit that loses it (`--strict` fails). `if id == 0` and a `Fail` arm count as not opened. Closing twice does no harm.
- `defer` is a word only at the start of a statement with a name after it; a variable, field or rule may still be called `defer`.

## FM Containers & Sorting
<!-- chunk: lists -->
<!-- brief: - Lists `[T]`: `xs[i]`, `xs[a..b]` (`b` excluded), `.len`, in place `.add(x)` / `.remove_at(i)` / `.pop()` -> `T?`, `.first` / `.last` -> `T?`, `.contains(x)`, `.index_of(x)` -> `Int?`, `.sorted(.k)` (the last sort is the primary key), `.reversed`; lists copy on assignment and parameters are copies. -->
- Lists `[T]`: `[3, 1, 2]`, empty `[Int]()`; `xs[i]` counts from 0 (out of range or negative faults R803); `xs[a..b]` (`b` excluded), `xs[a..]` (a bound outside `0..xs.len`, or `b` before `a`, faults R803; slices of lists, `Text` and `Bytes` never clamp); `xs.len`, `xs.is_empty`.
- In place, only on a named list (variable, field or item; `[1].add(2)` is an error): `xs.add(x)` -> `Nothing`, `xs.remove_at(i)` -> `T`, `v = xs.pop()` -> `T?` (`Absent` when empty: `xs.pop().or(d)`).
- `xs.first()` -> `T?`, `xs.last()` -> `T?`, `xs.min()` -> `T?`, `xs.max()` -> `T?`, `xs.sum()` -> `T`, `xs.count(x)` -> `Int`, `xs.join(sep)` -> `Text` (or properties `.first`/`.last`/`.min`/`.max`/`.sum`); `x in xs` or `xs.contains(x)` -> `Bool`; `xs.index_of(x)` -> `Int?`.
- `xs.as_text` -> `Text?` (`[Int]` code points to their characters, the reverse of `s.codes`; `Absent` when one is below 1, a surrogate or above 1114111).
- New lists, `xs` unchanged: `xs.sorted`, `xs.sorted(desc)` -> `[T]`, `xs.sorted(.field)`, `xs.reversed()` -> `[T]`, `xs.unique()` -> `[T]`, `xs.concat(other)` -> `[T]` (two keys: the LAST sort is the primary key, `ps.sorted(.name).sorted(.age)` orders by age, then name).
- Loops: `each x from xs ... end`, `each i from 0..xs.len ... end`.
- Lists copy on assignment: after `b = a` and `b.add(3)`, `a` is unchanged. A parameter is a copy too: a rule that changes a list returns it (`xs = bump(xs)`). So is the item of an `each`: change the list by index (`xs[i].n += 1`).
<!-- chunk: round -->
<!-- brief: - Float/Math: `x.round(d)` -> `Float`, `x.fixed(d)` -> `Text` (`d` 0..15), `x.floor` / `x.ceil` -> `Int`, `x.abs`, `x.sqrt`. -->
  - Decimal tie-away-from-zero rounding & numeric methods: `x.round(digits)` -> `Float`, `x.fixed(digits)` -> `Text` (a literal `digits` must be 0 to 15), `x.sqrt()` -> `Float`, `x.pow(y)` -> `T`, `x.min(y)` -> `T`, `x.max(y)` -> `T`; properties `x.floor` / `x.ceil` -> `Int`, `x.abs`. On an Int, `n.pow(k)` takes an Int `k` and gives an `Int` (`2.pow(10) == 1024`): a negative `k` faults R814, a result that does not fit faults R801, and a Float power is an error (write `Float(n).pow(0.5)`). The tie goes away from zero on the decimal text: `2.5.round(0)` is `3.0`, `(-2.5).round(0)` is `-3.0`, `1.005.round(2)` is `1.01`, `(-2.5).fixed(0)` is `"-3"`.
- `-2.5.floor` means `(-2.5).floor`.
- `Text(Float)` and `out.print` show the shortest text that reads back exactly (`0.30000000000000004`)
<!-- chunk: peritem -->
<!-- brief: - Per-item: `xs.map(x => x * 2)`, `xs.keep(rule)`, `xs.any(rule)`, `xs.all(rule)`, `xs.fold(start, (acc, x) => ..)` (pure non-fails rule: inline, its name, `mod.rule` or a rule value). -->
- Per-item rules: `xs.map(rule)` -> `[U]`, `xs.keep(rule)` -> `[T]`, `xs.any(rule)` -> `Bool` (stops at first `true`; `false` on empty), `xs.all(rule)` -> `Bool` (stops at first `false`; `true` on empty). The rule takes one parameter (the item), neither a capability nor a record that holds one, cannot be `fails`, and for `keep`/`any`/`all` returns `Bool`; write an inline rule (`xs.map(x => x * 2)`), a rule of this file (`xs.map(double)`), of a module (`xs.map(helper.double)`) or a rule value (`xs.map(f)`, `xs.sorted(b.key)`). Items run left to right.
- `xs.fold(start, rule)` -> `A`, the type of `start`: the rule takes the value so far and the item, and gives the next value (`xs.fold(0, (sum, x) => sum + x)`; `start` on an empty list). Start a Float sum with `0.0` and an empty list with its type (`[Int]()`). For a step that is more than one expression write an `each` loop.
```
rule is_even(n Int) Bool
    n % 2 == 0
end

rule all_even(xs [Int]) Bool
    xs.all(is_even)
end

rule over(xs [Int], lim Int) [Int]
    xs.keep(x => x > lim)
end

rule longest(ws [Text]) Int
    ws.fold(0, (best, w) => best.max(w.len))
end

>> over([1, 5, 9], 4) == [5, 9]
>> longest(["a", "abc"]) == 3
```
<!-- chunk: rulevalues -->
<!-- brief: - Rules as values: `f = double`, `helper.double`; type `rule(Int, Text) Bool`, `rule(Text) Int fails Text`, `rule(Text)` (types only, no names); call `f(3)`, `b.on_press(3)`, `fs[0](3)`. `?` belongs to the result (`rule() Text?`); an optional rule is `(rule() Text)?`. No `==`, `<`, map key, set item, JSON or constant. -->
- A rule's name without `(..)` is a value: `f = double`, `apply(helper.double, 3)`, `return next`. Its type is written like the rule, without names: `rule(Int) Bool`, `rule(Text) Int fails Text`, `rule(Text)` (returns `Nothing`), `rule() Text`. A rule type stands wherever a type does: parameter, result, record or choice field, list item, map value.
```
data Button
    label Text
    on_press rule(Int) Int
end

rule double(n Int) Int
    n * 2
end

rule next(n Int) Int
    n + 1
end

rule twice(f rule(Int) Int, n Int) Int
    f(f(n))
end

rule press(b Button, n Int) Int
    b.on_press(n)
end

rule run_all(fs [rule(Int) Int], n Int) [Int]
    out = [Int]()
    each f from fs
        out.add(f(n))
    end
    out
end

>> twice(double, 3) == 12
>> press(Button("go", next), 4) == 5
>> run_all([double, next], 5) == [10, 6]
```
- `?` after the result belongs to the result: `rule() Text?` gives a `Text?`. An optional rule is `(rule() Text)?`; take it out first (`when f` / `Hold(g) => g()`, or `f.or(double)(3)`).
- The types must match exactly: a rule that `fails Text` does not fit `rule(Int) Int`. `f(x)?` works when the type says `fails`.
- A named rule carries nothing with it; an inline rule carries copies of the locals it reads (topic `inline`). A capability a `rule(..)` uses is a parameter, visible in its type (`rule(io.Out, Text)`); a value that holds one is an `action(..)`. `main` and `native` rules cannot be values.
- `==`, `<`, `in`, `.unique`, a map key, a set item, `json.emit`, `json.parse<T>` and a top-level constant refuse a rule value and a record that holds one. `Text(f)` shows the type.
- A variable, parameter or `when` name that holds a rule value cannot have the name of a rule of the file (error naming both); other variables still can (`count = count(xs)`).
<!-- chunk: inline -->
<!-- brief: - Inline rules: `x => e`, `(a, b) => e`, `() => e`, one expression. Types come from the place it goes to; else write them: `f = (x Int) => x + n`. Outer locals are copied when it is made and cannot be changed inside. `action(Int)` is a rule value that may hold a capability: `Button("go", n => out.print(n))` with a field `on_press action(Int)`. `each x from f` calls `f`, a `rule() T?` or `action() T?`, until it gives `Absent`; `each x from f?` when it can fail. -->
- An inline rule is one expression: `x => x * 2`, `(a, b) => a + b`, `() => 0`. It goes where a rule value goes: a list method, an argument, a field, a list or map, a result. Its parameter types come from that place; where nothing says them, write them: `f = (x Int) => x * 2`. For more than one expression write a named rule and call it: `x => step(x, n)`.
- It may read the locals and parameters around it. Each is copied when the inline rule is made, so a later change is not seen, and changing one inside is an error ("`total` was captured as a copy, so this change would be lost; return the new value, or keep it in a `Cell`"): build a value with `.fold` or an `each` loop, or keep it in a `Cell` (topic `cell`).
- `action(Int) Text` is the type of a rule value that may hold a capability. An inline rule that reads a capability, a record that holds one, or another action is an action. A plain rule fits an `action` place, an action never fits a `rule` place, and the list methods take no action: use `each`. A record with an `action` field is treated as a capability.
- `each x from f` with a rule value `f` of type `rule() T?` or `action() T?` calls `f()` for each turn and ends at the first `Absent`; `x` is the `T`. When its type says `fails E`, write `each x from f?`, in a rule that `fails E`: a `Fail` leaves the loop and the rule, as any `?` does. The source is worked out once, before the first turn (`each line from r.next_line?`). A rule that takes arguments goes in an inline rule: `next = () => files.read_line(id)`.
- A bare `x => ..` at the start of a line inside a `when` reads as an arm: write `(x) => ..`. Parameters cannot reuse the name of a variable in scope.
```
data Src
    next_line action() Text fails fs.Error
end

rule opened(files fs.Files, path Text) Src
    Src(() => files.read(path))
end

rule adder(k Int) rule(Int) Int
    x => x + k
end

rule sums(xs [Int], k Int) [Int]
    f = (x Int) => x + k
    xs.map(f)
end

rule longest(files fs.Files, path Text) Int fails fs.Error
    id = files.open(path)?
    defer files.close(id)
    next = () => files.read_line(id)
    best = 0
    each line from next?
        best = best.max(line.len)
    end
    Pass(best)
end

>> adder(5)(1) == 6
>> sums([1, 2], 10) == [11, 12]
>> opened(fs.fake({"a": "hi"}), "a").next_line().or("") == "hi"
>> longest(fs.fake({"a": "one\nthree\n"}), "a") == Pass(5)
```
<!-- chunk: cell -->
<!-- brief: - `Cell<T>`: a place several rules share: `hits = Cell(0)`, `hits.get` (a copy), `hits.set(v)`. A copy of a Cell is the same Cell. `T` is plain data (no rule, capability, Cell or plugin handle such as an open database). It counts as a capability: an inline rule that captures one is an `action`; no `==`, print, map key, JSON or constant. -->
- `Cell(v)` makes a `Cell<T>` that starts with the value `v`: `Cell(0)`, `Cell([Text]())` (an empty value needs its type). `c.get` gives a copy of what it holds, `c.set(v)` replaces it. Assigning a Cell, passing it, storing it in a record or capturing it keeps the same Cell, so all of them see a `.set`. Use one for state that outlives a call: a counter in a callback, a cache, a test double, the place an `each` source has reached. For everything else return the changed value.
- `.get` is a copy, so `c.get.add(x)`, `c.get[0] = x` and `c.get.n = x` are errors. Take, change, put back: `xs = c.get`, `xs.add(x)`, `c.set(xs)`.
- `T` is plain data: numbers, text, lists, maps and records of them. A rule value, an `action`, a capability, a Cell, a `Buffer`, or a list or record that holds one is an error, so cells never point at each other. A native plugin handle, or anything holding one, is an error too: keep it in its own variable.
- A Cell counts as a capability. A record that holds one does too, and an inline rule that captures one is an `action(..)`. `==`, `<`, `in`, a map key, printing the Cell itself, `json.emit` and constants refuse it; use `c.get`. Only `.set` is a side effect: `c.set(c.get + 1)` and `a.get + a.get` are fine, but `bump(c) + c.get` is an error when `bump` takes the Cell: bind the call first.
```
data Clicks
    on_press action(Text)
    log Cell<[Text]>
end

rule clicks() Clicks
    log = Cell([Text]())
    Clicks(name => note(log, name), log)
end

rule note(log Cell<[Text]>, name Text)
    names = log.get
    names.add(name)
    log.set(names)
end

rule count_to(n Int) action() Int?
    at = Cell(0)
    () => next_n(at, n)
end

rule next_n(at Cell<Int>, n Int) Int?
    if at.get >= n
        return Absent
    end
    at.set(at.get + 1)
    Hold(at.get)
end

rule pressed() [Text]
    c = clicks()
    c.on_press("a")
    c.on_press("b")
    c.log.get
end

rule total(n Int) Int
    sum = 0
    each i from count_to(n)
        sum += i
    end
    sum
end

>> pressed() == ["a", "b"]
>> total(3) == 6
```
<!-- chunk: sorting -->
<!-- brief: - Sorting: `xs.sorted`, `xs.sorted(desc)`, `xs.sorted(.field)`, `xs.sorted(.field, desc)`, `xs.sorted(p => p.x + p.y)`, `xs.sorted(key_rule)`. -->
- Sorting: `xs.sorted`, `xs.sorted(desc)`, `xs.sorted(.field)`, `xs.sorted(.field, desc)`, `xs.sorted(p => p.x + p.y)`, `xs.sorted(key_rule)`, `xs.sorted(module.key_rule)` (the rule takes one parameter of the item type). The sort is stable: items with an equal key keep their order, also with `desc`. One key per sort; for two keys sort by the second key first: `xs.sorted(.b).sorted(.a)`.
<!-- chunk: maps -->
<!-- brief: - Maps `{K: V}` (`Text`/`Int` keys): `{}`, `{K: V}()`, `m[k] = v`, `m.get(k)` -> `V?`, `k in m`, `m.remove(k)`, `m.keys`, `m.values`, `m.len`. -->
- Maps `{K: V}` (`K` is `Text` or `Int`; a Float, Bool or list key, or a Float lookup in an `Int` map, is an error): `{}` or `{K: V}()`, `m[k] = v`, `m[k] += delta`, `m.get(k)` -> `V?`, `m.remove(k)` -> `V?`, `m.contains(k)` -> `Bool` (or `k in m`), `m.keys`, `m.values`, `m.len`. `m[k]` on a missing key faults R804 (use `m.get(k)`); `m[k] += delta` on a missing key starts from 0. A map literal with mixed value types is only valid written directly inside `json.emit(...)`; binding it to a variable first is an error (use a `data` record); Int and Float values alone are not mixed, they make one `{K: Float}` map. Order: a map keeps insertion order (the order keys were first added, stable): `each`, `m.keys`, `m.values`, `Text(m)` and `json.emit` all follow it; writing an existing key keeps its place, `m.remove(k)` leaves the others where they were, and a key added again after a remove goes to the end. `m.remove(k)` and `s.remove(x)` are O(1) on average (no pass over the map), `k in m` and `m[k]` too.
<!-- chunk: sets -->
<!-- brief: - Sets `{T}` (`T` is `Text` or `Int`): `{a, b}`, empty `{Text}()` (`{}` is always an empty map), `s.add(x)` / `s.remove(x)` (in place, no result), `x in s`, `x not in s`, `.len`, `.is_empty`, `each x from s`, `.to_list`, `xs.to_set`, `.sorted` / `.sorted(desc)` -> `[T]`, `s.union(t)`, `s.intersect(t)`, `s.minus(t)` -> `{T}`. Items keep the order first added, also after a `remove` (a re-added item goes to the end; `each`, `to_list`, `Text(s)` show `{"a", "b"}`); `==` ignores order; no index, no `<`, no `.contains` (write `x in s`); `json.emit` writes an array and `json.parse<{T}>` reads one. -->
- Sets `{T}` (`T` is `Text` or `Int`): `{a, b}`, empty `{Text}()` (`{}` is always an empty map), `s.add(x)` -> `Nothing`, `s.remove(x)` -> `Nothing` (in place), `x in s`, `x not in s`, `.len`, `.is_empty`, `each x from s`, `.to_list`, `xs.to_set`, `s.sorted(desc)` -> `[T]`, `s.union(t)` -> `{T}`, `s.intersect(t)` -> `{T}`, `s.minus(t)` -> `{T}`. Items keep the order first added, also after a `remove` (a re-added item goes to the end; `each`, `to_list`, `Text(s)` show `{"a", "b"}`); `==` ignores order; no index, no `<`, no `.contains` (write `x in s`); `json.emit` writes an array and `json.parse<{T}>` reads one.
<!-- chunk: bytes -->
<!-- brief: - `Bytes`: `Bytes(txt)`, `Bytes([ints])` -> `Bytes?`, `b.len`, `b[i]` -> `Int`, `b[a..b]`, `b.as_text` -> `Text?`, `b.uint32_be(at)` (topic `buffer`), `base64.encode(b)`, `base64.decode(t)` -> `Text?`, `base64.decode_bytes(t)` -> `Bytes?`. -->
- `Bytes` (immutable, no literal; `Bytes` is a reserved name): `Bytes(text)` -> `Bytes`, `Bytes(xs)` with `xs [Int]` -> `Bytes?` (`Absent` if an item is outside 0..255), `b.as_text` -> `Text?` (`Absent` when not valid UTF-8 or when it holds a NUL byte), `b.to_list` -> `[Int]`, `.len`, `.is_empty`, `b[i]` -> `Int` (fault R803 out of range), `b.get(i)` -> `Int?`, `b[a..b]`, `b.concat(other)` -> `Bytes` (copies both sides, so `b = b.concat(x)` in a loop costs more as `b` grows: for many pieces add them to a `[Bytes]` and call `pieces.join(sep)` -> `Bytes`, one pass, `sep` is `Bytes`, `Bytes("")` for none), `==` / `!=` only (no `+`, no `<`, no `in`, no `each` (write `each i from 0..b.len`), no `b[i] = x` (bytes that change are a `Buffer`), no `json.emit`: use `base64.encode(b)`). `Text(b)` and f-strings show `Bytes(0aff00)`. Files: `files.read_bytes(p)` -> `Bytes fails fs.Error` (also on `fs.Read`), `files.write_bytes(p, b)` -> `Nothing fails fs.Error`; `files.write` takes Text only. `hash.sha1` / `sha256` / `sha512` and `base64.encode(t)` -> `Text` take Text or Bytes, `base64.decode(t)` -> `Text?`, `base64.decode_bytes(t)` -> `Bytes?` (any bytes). HTTP, `proc` and socket data come as Bytes too (`r.bytes`, `r.stdout_bytes`, `net.read`; a request body or `net.write` data may be Bytes).
<!-- chunk: buffer -->
<!-- brief: - `Buffer`: bytes that change in place: `buf = Buffer(n)` (zeros) or `Buffer(bytes)`, `buf[i]`, `buf[i] = x` (0..255), `buf.len`, `buf.fill(a, b, x)`, `buf.write(at, bytes)`, `buf[a..b]` / `buf.to_bytes` -> `Bytes` (copies). A copy of a Buffer is the same Buffer, so a rule that gets one can change it. Numbers at a byte offset, also read from `Bytes`: `b.int16_le(at)`, `buf.set_int16_le(at, x)`; kinds `int8`, and `_le` / `_be` of `int16 uint16 int32 uint32 int64 float32 float64`. It counts as a capability: no `==`, print, map key, JSON, constant or `Cell`. -->
- `Buffer(n)` makes `n` zero bytes and `Buffer(b)` starts as a copy of the `Bytes` `b`; the length never changes. Use one for pixels, sound, and file or wire formats; use `Bytes` for data that stays as it is. `buf.len`, `buf.is_empty`, `buf[i]` -> `Int`, `buf[i] = x`, `buf[i] += x`, `buf.fill(a, b, x)` -> `Nothing` (`b` excluded), `buf.write(at, bytes)` -> `Nothing`, `buf[a..b]` -> `Bytes` and `buf.to_bytes` -> `Bytes` (both copies). No `each` over one: write `each i from 0..buf.len`.
- Assigning a Buffer, passing it, storing it in a record or capturing it keeps the same Buffer: `invert(buf)` changes the bytes of the caller, and nothing is copied. A second Buffer is `Buffer(buf.to_bytes)`.
- Numbers at a byte offset, read from a Buffer or from `Bytes` (`_le`: the lowest byte comes first, `_be`: the highest): `b.int8(at)` -> `Int`, `b.int16_le(at)` -> `Int`, `b.int16_be(at)` -> `Int`, `b.uint16_le(at)` -> `Int`, `b.uint16_be(at)` -> `Int`, `b.int32_le(at)` -> `Int`, `b.int32_be(at)` -> `Int`, `b.uint32_le(at)` -> `Int`, `b.uint32_be(at)` -> `Int`, `b.int64_le(at)` -> `Int`, `b.int64_be(at)` -> `Int`, `b.float32_le(at)` -> `Float`, `b.float32_be(at)` -> `Float`, `b.float64_le(at)` -> `Float`, `b.float64_be(at)` -> `Float`. An unsigned byte is `b[i]`; an unsigned 64-bit number does not fit an `Int`: `int64_le` keeps its 64 bits. The offset counts bytes, not items: `float32` number `i` is at `i * 4`.
- The same numbers written in a Buffer: `buf.set_int8(at, x)` -> `Nothing`, `buf.set_int16_le(at, x)` -> `Nothing`, `buf.set_int16_be(at, x)` -> `Nothing`, `buf.set_uint16_le(at, x)` -> `Nothing`, `buf.set_uint16_be(at, x)` -> `Nothing`, `buf.set_int32_le(at, x)` -> `Nothing`, `buf.set_int32_be(at, x)` -> `Nothing`, `buf.set_uint32_le(at, x)` -> `Nothing`, `buf.set_uint32_be(at, x)` -> `Nothing`, `buf.set_int64_le(at, x)` -> `Nothing`, `buf.set_int64_be(at, x)` -> `Nothing`, `buf.set_float32_le(at, x)` -> `Nothing`, `buf.set_float32_be(at, x)` -> `Nothing`, `buf.set_float64_le(at, x)` -> `Nothing`, `buf.set_float64_be(at, x)` -> `Nothing`. An unsigned byte is `buf[i] = x`.
- Faults: outside the Buffer R803; a value that does not fit the kind R814 (`buf[0] = 256`, `set_int8(0, 200)`, a Float too large for `float32`); reading a float whose bytes are an infinity or not a number R806. `set_float32_le` rounds to 32 bits, so `0.1` comes back as `0.10000000149011612`.
- A Buffer counts as a capability. A record that holds one does too, and an inline rule that captures one is an `action(..)`. `==`, `<`, `in`, a map key, printing the Buffer itself, `json.emit`, constants and `Cell` refuse it; use `buf.to_bytes`. Only the writes are side effects: `buf[0] + buf[1]` is fine, but `bump(buf) + buf[0]` is an error when `bump` takes the Buffer: bind the call first.
- In a loop, take a Buffer out of a record or list first (`px = pic.pixels`); a native plugin can take one as a parameter and fill it in C with no copy (topic `native`).
```
rule invert(px Buffer)
    each i from 0..px.len
        px[i] = 255 - px[i]
    end
end

rule inverted(b Bytes) Bytes
    px = Buffer(b)
    invert(px)
    px.to_bytes
end

rule header(rate Int, volume Float) Bytes
    buf = Buffer(12)
    buf.write(0, Bytes("SND1"))
    buf.set_uint32_be(4, rate)
    buf.set_float32_le(8, volume)
    buf.to_bytes
end

rule mix(out Buffer, track Buffer, gain Float)
    each i from 0..out.len div 4
        at = i * 4
        out.set_float32_le(at, out.float32_le(at) + track.float32_le(at) * gain)
    end
end

rule mixed() Float
    out = Buffer(8)
    track = Buffer(8)
    track.set_float32_le(4, 3)
    mix(out, track, 0.5)
    mix(out, track, 0.5)
    out.float32_le(4)
end

>> inverted(Bytes("a")).to_list == [158]
>> header(48000, 0.5).uint32_be(4) == 48000
>> header(48000, 0.5).float32_le(8) == 0.5
>> mixed() == 3.0
```
<!-- chunk: text -->
<!-- brief: - Text: `.len`, `.trim`, `.trim(chars)`, `.lower`, `.upper`, `.words`, `.words(seps)`, `.lines`, `.chars`, `.split(sep)`, `.replace(a, b)`, `.after(p)`, `.starts_with(p)`, `.ends_with(p)`, `.contains(p)`, `.index_of(p)`, `.pad_start`/`.pad_end(w, fill)`, `.repeat`, `.is_digits`, `.is_letters`, `xs.join(sep)`. -->
- Text helpers: `.len` counts characters (Unicode code points, not bytes: `"é".len` is 1, `"日本".len` is 2, `Bytes("日本").len` is 6; a letter plus a separate combining mark is 2), `.trim`, `s.trim(chars)` -> `Text`, `.lower`, `.upper` (simple 1-to-1 locale-independent Unicode case mapping for Latin, Greek, and Cyrillic: e.g. `É` <-> `é`, while length-changing/locale-specific forms like `ß` stay `ß`), `.words`, `s.words(seps)` -> `[Text]`, `.lines`, `.chars`, `s.split(sep)` -> `[Text]`, `s.replace(a, b)` -> `Text`, `s.after(p)` -> `Text`, `s.starts_with(p)` -> `Bool`, `s.ends_with(p)` -> `Bool`, `s.contains(p)` -> `Bool`, `s.index_of(p)` -> `Int?`, `s.pad_start(w, fill)` -> `Text`, `s.pad_end(w, fill)` -> `Text` (the same, filled at the end), `s.repeat(n)` -> `Text` (a negative `n` faults R814), `s.count(sub)` -> `Int`, `.is_digits`, `.is_letters`, `xs.join(sep)`.
- String escapes `\t \n \r \" \\ \$ \u{HEX}`. `s.words(seps)` splits at any character of the Text `seps` and drops empty pieces (`"a,,b;c".words(",;")` is `["a", "b", "c"]`). There is no `pad_end` or repeat: `s + "".pad_start(w - s.len, " ")` pads right, `"".pad_start(n, "-")` repeats.
- `.words` with no argument splits on any run of whitespace (spaces, tabs, newlines) and drops empty pieces.
- A literal brace in an f-string is written doubled: `f"{{a}}"` prints `{a}`, and `f"{{{a}}}"` prints the value of `a` in braces. `\{` is refused (unknown escape). A plain string needs no doubling.
- An f-string prints an optional as it is: `f"{xs.first}"` gives `Hold(1)` or `Absent`, so unwrap with `.or(d)` first.
- Also on Text: `s[i]` (one character), `s[a..b]` (end excluded), `.index_of(p)` -> `Int?`, `.is_empty`, `.reversed`, `.codes` -> `[Int]` (code points).
- `.sorted`, `.unique` and `.concat` are for lists, not Text (an error): a sorted string is `s.chars.sorted.join("")`; join Text with `+`. `.count(x)` and `.join(sep)` always need their argument.
<!-- brief: - `hex`: `hex.encode/decode/int/text`. -->
- `hex`: `hex.encode(bytes)` -> `Text` (lower case, two digits a byte), `hex.decode(digits)` -> `Bytes?` (either case; `Absent` for an odd count or another character), `hex.int(digits)` -> `Int?` (1 to 16 digits read as the 64 bits, so `ffffffffffffffff` is -1; no sign or `0x`; in code write the literal `0xff`), `hex.text(n, width)` -> `Text` (at least `width` digits, never cut; a negative `n` as its 64 bits; `width` 0 to 1000).

## FM Capabilities & Stdlib
<!-- chunk: io -->
<!-- brief: - `io`: `sys.out` (`.print(v)`, `.warn(v)`, `.write_bytes(b)`), `sys.read_line()` -> `Text?`, `sys.stdin_bytes()` -> `Bytes`, `sys.env(k)` -> `Text?`, `io.fake_out()`. -->
- `io`: `sys.out` (`io.Out`: `out.print(v)` -> `Nothing`, `out.warn(v)` -> `Nothing` — prints `Text(v)` as one item; `out.print([Text])`, like `sys.print([Text])`, one line per element), `io.fake_out()` -> `io.Out` (`.printed` -> `[Text]`), `sys.print(v)` -> `Nothing`, `sys.warn(v)` -> `Nothing`, `sys.exit(n)` -> `Nothing`, `sys.read_line()` -> `Text?`, `sys.stdin_bytes()` -> `Bytes` (all left on stdin; `main` only; mixes with `read_line`), `out.write_bytes(b)` -> `Nothing` (`sys.out` or `io.Out`: raw bytes to stdout, no newline; `io.fake_out()` keeps them in `out.written` -> `Bytes`), `sys.env(name)` -> `Text?` (`Hold(v)` or `Absent`). (`sys.print([Text])` prints one line per element; `out.print([Text])` formats the list.) What you print reaches a pipe at once and a redirected file within about 0.1 s, so it is there while the program runs and stays if it is killed.
<!-- chunk: appdir -->
<!-- brief: - `sys.app_dir()` -> `Text`; `sys.os()`. `app_dir` is the folder of the running program (no trailing separator; `ui.fake(..)` makes it `/fake/app`). -->
- `sys.os()` -> `Text` is `"windows"`, `"linux"` or `"macos"`, never anything else. `sys.app_dir()` -> `Text` is the folder of the running program (no trailing separator; `ui.fake(..)` makes it `/fake/app`).
<!-- chunk: fs -->
<!-- brief: - `fs`: `sys.files`: `.read/read_bytes(p)`, `.read_at`, `.write/append(p, t)`, `.write_bytes(p, b)`, `.write_new/write_private(p, data)`, `.exists/info/space/remove/remove_temp/make_private/make_runnable(p)`, `.list/make_dir(d)`, `.move/copy(s, d)`, `.zip/zip_list/unzip`, `.set_modified(p, ms)`, `.temp_file/temp_folder(name)`, `.read_only/within(d)`, `fs.fake`. -->
- `fs`: `sys.files` (`fs.Files` / `fs.Read`): `.read(p)` -> `Text fails fs.Error`, `.read_at(p, offset, max)` -> `Bytes fails fs.Error` (up to `max` bytes from `offset`, empty at or past the end; a negative number or `max` over 8388608 faults R814; a cut can fall inside a character, so start at the next newline before `as_text`; also on `fs.Read`), `.write(p, txt)` -> `Nothing fails fs.Error`, `.append(p, txt)` -> `Nothing fails fs.Error`, `.replace(src, dst)` -> `Nothing fails fs.Error` (moves `src` over `dst`, replacing it in one step), `.exists(p)` -> `Bool` (false for a folder), `.list(dir)` -> `[Text] fails fs.Error`, `.make_dir(dir)` -> `Nothing fails fs.Error` (makes missing parent folders; succeeds if the folder is there), `.move(src, dst)` -> `Nothing fails fs.Error`, `.remove(p)` -> `Nothing fails fs.Error` (a file, or an empty folder), `.info(p)` -> `fs.Info fails fs.Error` (`.size` Int bytes, 0 for a folder; `.modified` Int ms since 1970, on the fake a counter that rises with each write, 0 if never written or a folder, or what `set_modified` gave; `.is_folder` Bool; `.is_link` Bool, true for symlinks/junctions, false on fake; a missing path or `file/` is `NotFound`; also on `fs.Read`), `.realpath(p)` -> `Text fails fs.Error` (canonical path with symlinks/junctions resolved; respects `read_only` confinement; also on `fs.Read`), `.copy(src, dst)` -> `Nothing fails fs.Error` (one file, never replaces: `Failed(p, "the destination already exists")`; the folder of `dst` must exist; a folder as `src` is `Failed`; not on `fs.Read`), `.sync(p)` -> `Nothing fails fs.Error` (waits until the file and its name are on the disk; a folder is `Failed`; not on `fs.Read`), `.zip(zip_path, [paths])` -> `Nothing fails fs.Error`, `.zip_list(zip_path)` -> `[Text] fails fs.Error` (one `"size name"` per entry, e.g. `"5 w/a.txt"`), `.unzip(zip_path, dir)` -> `Nothing fails fs.Error`, nothing is replaced (an existing zip or file is `Failed`); limits: 20000 entries, 512 MB a file, 2 GB in all (over them is `Failed`); the same on `fs.fake`. `.read_only(dir)` -> `fs.Read` (a path that leaves `dir` gives `Fail(fs.Denied(p))`, an absolute path inside it works; a file with a NUL byte gives `Fail(fs.Failed(p, ...))`), `.within(dir)` -> `fs.Files` (the same limit, and it can write); fakes `fs.fake_read(routes)` -> `fs.Read`, `fs.fake(routes)` -> `fs.Files`; errors `fs.NotFound(p)`, `fs.Denied(p)`, `fs.BadPath(p)`, `fs.Failed(p, reason)`. On Windows a name part ending in a dot or space, holding `:` (not the drive) or naming a device (`nul`, `con`, `com1`, ..; `con.txt` is fine) is `fs.BadPath` (`exists` is false); Linux, macOS and `fs.fake` take it as written. The current folder is `sys.files.realpath(".")`.
- Power cuts: `write`, `append`, `copy` and `replace` return before the disk has the bytes; only `files.sync(p)` waits for it (a few ms a call). To save so that a power cut leaves the old file or the new one: `f.write("x.new", t)?`, `f.sync("x.new")?`, `f.replace("x.new", "x")?`, and `f.sync("x")?` when the new one must be there before the program goes on. A folder made just before is not flushed by itself.
- `files.read` and `read_bytes` read to the end of the file, whatever size the system reports: a Linux `/proc` or `/sys` file gives its text (its `files.info(p)?.size` is still 0 or 4096).
- `Text` is always valid UTF-8 (a source file that is not is refused too; environment variables and arguments get `U+FFFD` for a bad byte). `files.read` and `files.read_line` fail on a file or line that is not (`read_bytes` reads it); where a call cannot fail (`sys.read_line`, a web reply's `.body`, a program's `.stdout`) each bad byte becomes `U+FFFD`, and `.bytes` / `.stdout_bytes` keep every byte as it came.
- `files.read(p)` drops a UTF-8 byte order mark at the start, so reading and writing a file back removes it; `read_bytes` / `write_bytes` keep it.
- `.write_new(p, data)` -> `Nothing fails fs.Error` (`data` Text or Bytes) makes a file only if nothing has that name, in one step: else `Failed(p, "the destination already exists")`, for a folder and a link too. Use it for a lock file, never `exists` and then `write`.
- One folder: `files.read_only(dir)` and `files.within(dir)` refuse (`fs.Denied`) every path and every link that leads out, for all calls, both ends of `move`, `copy` and `replace`, and `zip` / `unzip`; links that stay inside work. The test is made on what is opened, so a link swapped in during the call does not get out. `.within(a).within(b)` is never wider than `.within(a)`. Not seen: a hard link to a file outside, a disk mounted inside `dir`, a subfolder moved out while a call uses it. `dir` itself is looked up by its name at each call. For a native plugin the folder is held while the plugin uses it (on Windows it then cannot be renamed); on Linux and macOS a plugin that does not open from the held folder is refused (`hua_plugin.h`).
- Private files: `.write_private(p, data)` -> `Nothing fails fs.Error` (Text or Bytes) writes a file that only its owner may use from the moment it exists. It makes a new file and puts it in the place of the old one, so a link at `p` is replaced, not followed. `.make_private(p)` -> `Nothing fails fs.Error` does it to a file or folder that is there (who has it open keeps it; files made in the folder later are private too; on Windows a file already in the folder, or moved into it, keeps its own access list). Both fail on a disk without access rights (FAT). An administrator (root) can always read. `.make_runnable(p)` -> `Nothing fails fs.Error` lets those who may read a file run it; on Windows it only tests that the file is there.
- Temporary files: `.temp_file(name)` -> `Text fails fs.Error` makes a new empty file and gives its whole path, `.temp_folder(name)` -> `Text fails fs.Error` a folder; 16 random characters go before the extension (`temp_file("frame.png")` gives `.../frame-3f9a1c0e5b7d2a46.png`). `name` is 1 to 64 letters, digits, `.`, `-`, `_`, with no `.` first or last (else `BadPath(name)`). They are made in the system's temporary folder, or in `dir` itself with `files.within(dir)` (so `replace` can put the file in its place there), for their owner only (plain on a disk without access rights). `.remove_temp(p)` -> `Nothing fails fs.Error` removes one, a folder with all it holds; one that is gone is fine, any other path is `Denied(p)`. What is left goes at the end of the program: the last line, `sys.exit` or a fault (not when it is killed from outside). To keep one, `move` or `replace` it away. On `fs.fake` the names count up (`/tmp/frame-000001.png`), a `within("d")` one gets a name inside `d`, and nothing is removed at the end.
- `.space(p)` -> `fs.Space fails fs.Error` (`.free` Int bytes this user may still write, `.total` Int, of the disk that holds the file or folder `p`; also on `fs.Read`). `fs.fake(routes)` has 1099511627776 bytes and never fills; `fs.fake(routes, size)` -> `fs.Files` is a disk of `size` bytes (R814 when the routes do not fit): `.free` is what the files leave, and a write, copy or unzip that does not fit is `Failed(p, "the disk is full")` with nothing written, so a test can fill the disk.
- `.set_modified(p, ms)` -> `Nothing fails fs.Error` sets what `info(p)?.modified` gives, of a file or a folder (`copy` gives the new file the time of the copying, so `f.set_modified(dst, f.info(src)?.modified)?` after it keeps the old one). It follows a link and leaves the time of the last use alone. A time the disk cannot hold, or one before 1970, is `Failed(p, "the system does not take this time")` and changes nothing; FAT keeps steps of 2 seconds. Close a file you are writing first.
- Links: writing goes through a link to the file it names. To a link that leads nowhere `write`, `write_bytes` and `append` are `fs.Failed(p, "it is a link to a file that does not exist")` and make nothing; `info` answers for it with `.is_link` true, `exists` is false.
- Permissions on Linux and macOS: `copy` gives the new file those of `src`. `replace` gives `src` those of the file it replaces when `src` has the ordinary ones of a new file, so `write` + `replace` keeps a 600 file private and a program runnable; a `src` with others keeps its own. On Windows a new file has the rights of its folder.
- `fs.fake` / `fs.fake_read` accept `{Text: Bytes}`
- `fs.Files` is accepted where `fs.Read` is expected (it only loosens: `fs.Read` is still not accepted where `fs.Files` is).
- `files.zip` stores each path as given, so it takes relative paths to regular files only: an absolute path (`/x`, `C:\x`), a `.` or `..` part, a `:`, a folder, a pipe or a device is `fs.Failed` with the reason. `unzip` refuses an archive with such a name.
- `files.zip`, `zip_list` and `unzip` work on `fs.fake` (stored entries, the same checks as the real disk). `hua check|test|build` on a plugin's own source file that is native or has data files says so (test it through `use <plugin>`, e.g. its `tests/all.hua`).
- File-reading `main` example:
```
rule main(sys) fails fs.Error
    if sys.args.len == 0
        return Pass(Nothing)
    end
    sys.print(sys.files.read(sys.args[0])?)
    Pass(Nothing)
end
```
<!-- chunk: fsstream -->
<!-- brief: - `fs` streaming (a file larger than memory): `id = files.open(p)?` -> Int (`fs.NotFound` for a missing file or a folder, `fs.Denied` outside a limited capability; also on `fs.Read`), `files.read_chunk(id, max)` -> `Bytes? fails fs.Error` (exactly `max` bytes unless the end came first, at most 8 MB; `Absent` at the end), `files.read_line(id)` -> `Text? fails fs.Error` (no `\n` / `\r\n`; the last line even with no newline; a leading BOM dropped; a NUL byte or a line over 64 MB is `fs.Failed`), `files.close(id)`; chunks and lines mix on one reader; a bad or closed id is `fs.Failed`; the fake reads a snapshot of the stored file. -->
<!-- brief: - Written piece by piece: `id = files.open_write(p)?` (made or emptied) or `files.open_update(p)?` (read and write, nothing emptied), `files.write_chunk(id, data)?` (Text or Bytes), `files.seek(id, pos)?`, `files.seek_end(id)?` / `files.pos(id)?` -> Int, `files.close(id)`. With a `Buffer`, nothing copied: `files.read_into(id, buf, at, max)?` -> Int (0 at the end), `files.write_from(id, buf, at, count)?`. -->
- `fs` streaming (a file larger than memory): `files.open(p)` -> `Int fails fs.Error` (`fs.NotFound` for a missing file or a folder, `fs.Denied` outside a limited capability; also on `fs.Read`), `files.read_chunk(id, max)` -> `Bytes? fails fs.Error` (exactly `max` bytes unless the end came first, at most 8 MB; `Absent` at the end), `files.read_line(id)` -> `Text? fails fs.Error` (no `\n` / `\r\n`; the last line even with no newline; a leading BOM dropped; a NUL byte or a line over 64 MB is `fs.Failed`), `files.close(id)` -> `Nothing`; chunks and lines mix on one reader; any number of readers at once (the system limits it); a bad or closed id is `fs.Failed`; the fake reads a snapshot of the stored file.
- Written through an id: `files.open_write(p)` -> `Int fails fs.Error` (makes the file, or empties it; writing only), `files.open_update(p)` -> `Int fails fs.Error` (reading and writing; empties nothing, makes a missing file), `files.write_chunk(id, data)` -> `Nothing fails fs.Error` (`data` Text or Bytes, any size, all of it at the position), `files.seek(id, pos)` -> `Nothing fails fs.Error` (bytes from the start; below 0 faults R814; a write past the end leaves zeros in the gap), `files.seek_end(id)` -> `Int fails fs.Error` (to the end; gives that position, so the size, and the way to append), `files.pos(id)` -> `Int fails fs.Error`. Example: `id = files.open_write(p)?`, `defer files.close(id)`, `files.write_chunk(id, body)?`, `files.seek(id, 0)?`, `files.write_chunk(id, header)?`.
- Into and out of a `Buffer`, with no copy and no size limit: `files.read_into(id, buf, at, max)` -> `Int fails fs.Error` (fills `buf` from byte `at`; exactly `max` bytes unless the end came first; gives the count, 0 at the end; also on `fs.Read`; mixes with `read_chunk` and `read_line`), `files.write_from(id, buf, at, count)` -> `Nothing fails fs.Error` (`count` bytes of `buf` from byte `at`). A range outside `buf` faults R803. A whole file: `buf = Buffer(files.info(p)?.size)`, `id = files.open(p)?`, `n = files.read_into(id, buf, 0, buf.len)?`.
- Which id takes what: `read_chunk` and `read_into` one of `open` or `open_update`, `read_line` only one of `open`, `write_chunk` and `write_from` one of `open_write` or `open_update`, `seek` / `seek_end` / `pos` every one; the wrong kind is `fs.Failed`. A folder is `Failed(p, "it is a folder")`, a missing parent folder `NotFound(p)`, a full disk `Failed(p, "the disk is full")` on the `write_chunk` (a part may be written). Nothing is held back in memory: other readers see each piece at once, `close` cannot fail, `files.sync(p)` works while the file is open. Close before `replace`, `move` or `remove`: on Windows the old name can stay until the id is closed. No truncate: write a new file, then `replace`.
<!-- chunk: path -->
<!-- brief: - `path`: `path.join(a, b)`, `path.name(p)`, `path.stem(p)`, `path.ext(p)`, `path.parent(p)`, `.safe_name`, `.is_absolute`. -->
- `path`: `path.join(a, b)` -> `Text`, `path.name(p)` -> `Text`, `path.stem(p)` -> `Text`, `path.ext(p)` -> `Text`, `path.parent(p)` -> `Text`, `path.is_absolute(p)` -> `Bool` (starts with `/`, `\` or a drive such as `C:\`; the same on every system; `C:x` is not), `path.safe_name(t)` -> `Text` (a file name every system takes: `/ \ : * ? " < > |` and control characters become `_`, no dot or space at the end, `_` before a device name, `_` for nothing left, at most 255 bytes; two texts can give the same name).
<!-- chunk: time -->
<!-- brief: - `time`: `sys.clock` / `time.fake_clock(ms)` -> `time.Clock`, `clock.now_ms()` -> `Int`, `clock.mono_ms()` -> `Int` (monotonic ms; time actions via difference of two calls; a fake's is not its `now_ms`; both move with `sleep`), `clock.mono_us()` -> `Int` (the same clock in microseconds), `clock.sleep(ms)` -> `Nothing` (fake advances at once; console programs only), `clock.offset_min(ms)` -> `Int` (minutes east of UTC; `-300` for New York in winter; fake gives 0), `time.from_ms(ms)` -> `time.DateTime`, `time.iso(dt)` -> `Text`. -->
- `time`: `sys.clock` / `time.fake_clock(ms)` -> `time.Clock`, `clock.now_ms()` -> `Int`, `clock.mono_ms()` -> `Int` (monotonic ms; time actions via difference of two calls; a fake's is not its `now_ms`; both move with `sleep`), `clock.mono_us()` -> `Int` (the same clock in microseconds), `clock.sleep(ms)` -> `Nothing` (fake advances at once; console programs only), `clock.offset_min(ms)` -> `Int` (minutes east of UTC; `-300` for New York in winter; fake gives 0), `time.from_ms(ms)` -> `time.DateTime`, `time.iso(dt)` -> `Text`.
<!-- chunk: rand -->
<!-- brief: - `rand`: `sys.random` / `rand.fake(seed)` -> `rand.Source`, `rng.int(lo, hi)` -> `Int`, `rng.float()` -> `Float`, `rng.pick(xs)` -> `T?`, `rng.shuffled(xs)` -> `[T]`, `rng.bytes(n)` -> `Bytes`; if the operating system random source is missing it faults (R811). -->
- `rand`: `sys.random` / `rand.fake(seed)` -> `rand.Source`, `rng.int(lo, hi)` -> `Int`, `rng.float()` -> `Float`, `rng.pick(xs)` -> `T?`, `rng.shuffled(xs)` -> `[T]`; if the operating system random source is missing it faults (R811).
- `rng.bytes(n)` -> `Bytes`: `n` random bytes (`sys.random`: from the operating system, the source for keys and salts; `rand.fake(seed)`: repeatable); `n` below 0 faults (R814), above 67108864 faults (R809).
<!-- chunk: json -->
<!-- brief: - `json`: `json.emit(v)` -> `Text`, `json.emit_pretty(v)` -> `Text`, `json.parse<T>(txt)` -> `T fails json.Error` (shape of `T` checked; extra fields allowed; `Int` rejects `3.0`, `Float` accepts `3`; an integer outside 64 bits is the nearest Float where `T` has a `Float`, ignored in an extra field, and elsewhere (`Int`, `json.Value`, untyped `json.parse`) an error that names it). `json.parse(txt)` -> `json.Value fails json.Error` (untyped JSON): branch with `when v` on `json.Null`, `json.Bool(b)`, `json.Int(n)`, `json.Float(x)`, `json.Text(s)`, `json.List(xs)` (`[json.Value]`), `json.Map(m)` (`{Text: json.Value}`), or read with `v.as_int`, `.as_float`, `.as_text`, `.as_bool`, `.as_list`, `.as_map` -> Option, `jv.get(key)` -> `json.Value?` (`Text` key or `Int` index), and `jv.or(default)` -> `json.Value`. A `json.Value` may sit inside `T`. Build with `json.Map({"a": json.Int(1)})`; test `v == json.Null`; `Text(v)` shows the inner value. A map literal with mixed value types is only valid written directly inside `json.emit(...)`; binding it to a variable first is an error. -->
- `json`: `json.emit(v)` -> `Text`, `json.emit_pretty(v)` -> `Text`, `json.parse<T>(txt)` -> `T fails json.Error` (shape of `T` checked; extra fields allowed; `Int` rejects `3.0`, `Float` accepts `3`; an integer outside 64 bits is the nearest Float where `T` has a `Float`, ignored in an extra field, and elsewhere (`Int`, `json.Value`, untyped `json.parse`) an error that names it). `json.parse(txt)` -> `json.Value fails json.Error` (untyped JSON): branch with `when v` on `json.Null`, `json.Bool(b)`, `json.Int(n)`, `json.Float(x)`, `json.Text(s)`, `json.List(xs)` (`[json.Value]`), `json.Map(m)` (`{Text: json.Value}`), or read with `v.as_int`, `.as_float`, `.as_text`, `.as_bool`, `.as_list`, `.as_map` -> Option, `jv.get(key)` -> `json.Value?` (`Text` key or `Int` index), and `jv.or(default)` -> `json.Value`. A `json.Value` may sit inside `T`. Build with `json.Map({"a": json.Int(1)})`; test `v == json.Null`; `Text(v)` shows the inner value. `json.Error` and `csv.Error` have `.message` and `.reason` (Text); `ai.Error` is read with `when`.
- A map literal with mixed value types is only valid written directly inside `json.emit(...)`; binding it to a variable first is an error:

```hua
use json

rule report_json(count Int, label Text) Text
    json.emit({"count": count, "label": label})
end
```
- `json.parse<{Text: json.Value}>(t).or({})` is typed `{Text: json.Value}` (it was left open, so `.as_map` gave Absent).
- `json.emit` and `json.emit_pretty` both write `Absent` as `null` (a Hold list or map stays on one line in `emit_pretty`).
<!-- chunk: csv -->
<!-- brief: - `csv`: `csv.parse(txt)` -> `[[Text]] fails csv.Error` (header row included; use `?`), `csv.emit(rows)` -> `Text`, `csv.emit_pretty(rows)` -> `Text`. `csv.recs<T>(txt)` -> `[T] fails csv.Error` builds records by matching header names to fields (any order, extra columns ignored, cells converted to the field type; a bad cell is an error naming row and column). -->
- `csv`: `csv.parse(txt)` -> `[[Text]] fails csv.Error` (header row included; use `?`), `csv.emit(rows)` -> `Text`, `csv.emit_pretty(rows)` -> `Text`. `csv.recs<T>(txt)` -> `[T] fails csv.Error` builds records by matching header names to fields (any order, extra columns ignored, cells converted to the field type; a bad cell is an error naming row and column).
<!-- chunk: regex -->
<!-- brief: - `regex`: `regex.matches(pat, s)` -> `Bool fails regex.Error`, `regex.find(pat, s)` -> `Text? fails regex.Error`, `regex.find_all(pat, s)` -> `[Text] fails regex.Error`, `regex.replace(pat, s, r)` -> `Text fails regex.Error`, `regex.split(pat, s)` -> `[Text] fails regex.Error`. -->
- `regex`: `regex.matches(pat, txt)` -> `Bool fails regex.Error`, `regex.find(pat, txt)` -> `Text? fails regex.Error`, `regex.find_all(pat, txt)` -> `[Text] fails regex.Error`, `regex.replace(pat, txt, repl)` -> `Text fails regex.Error`, `regex.split(pat, txt)` -> `[Text] fails regex.Error`; a bad pattern is `Fail(regex.BadPattern(pattern, reason))`, not a fault (R812 is retired), so use `?` (`n = regex.find_all("\\d+", s)?.len` in a rule that `fails regex.Error`) or `when e` / `regex.BadPattern(p, why) =>`; `.or(default)` ignores the failure on purpose.
- regex `(?:...)` is a non-capturing group, any other `(?...)` is BadPattern
<!-- chunk: http -->
<!-- brief: - `http`: `sys.http` (`http.Client`) or `http.fake(routes)` -> `http.Client`, `http.fake(routes, statuses)` -> `http.Client` (body Text or Bytes; status 200 unless `statuses` `{url: Int}` says otherwise; a url with no route is `Unreachable(url, "no fake route matched")`), `client.get(url)` -> `http.Response fails http.Error`, `client.post(url, body, content_type)` -> `http.Response fails http.Error`, `client.request(method, url, body, headers)` -> `http.Response fails http.Error` (body Text or Bytes; `http.Response` has `.status Int`, `.body Text` (cut at the first NUL byte), `.bytes Bytes`, `.ok Bool`: a 404 is a Response with `ok` false; `.headers {Text: [Text]}`, `.url Text`, `resp.header(name)` -> `Text?`). `http.Error`: `http.BadUrl(url)`, `http.Unreachable(url, reason)`, `http.TimedOut(url)`, `http.Tls(url, reason)`, `http.Failed(url, reason)`. On Linux/macOS the runtime speaks HTTP/HTTPS itself (no `curl`); Windows uses WinHTTP. Streams: `client.stream(method, url, body, headers)` -> `Int`, `client.read(id)` -> `Text`, `client.read_bytes(id, max, ms)` -> `Bytes?`, `client.state(id)` -> `Text` (`running`/`done:<status>`/`failed:<why>`), `client.status(id)` -> `Int?`, `client.header(id, name)` -> `Text?`, `client.close(id)` -> `Nothing`. Limits: `client.with_timeout(ms)`, `client.with_max_bytes(n)`, `client.no_redirects()` -> `http.Client`. -->
- `http`: `sys.http` (`http.Client`) or `http.fake(routes)` -> `http.Client`, `http.fake(routes, statuses)` -> `http.Client` (body Text or Bytes; status 200 unless `statuses` `{url: Int}` says otherwise; a url with no route is `Unreachable(url, "no fake route matched")`), `client.get(url)` -> `http.Response fails http.Error`, `client.post(url, body, content_type)` -> `http.Response fails http.Error`, `client.request(method, url, body, headers)` -> `http.Response fails http.Error` (body Text or Bytes; `http.Response` has `.status Int`, `.body Text` (cut at the first NUL byte), `.bytes Bytes`, `.ok Bool`: a 404 is a Response with `ok` false; `.headers {Text: [Text]}`, `.url Text`, `resp.header(name)` -> `Text?`). `http.Error`: `http.BadUrl(url)`, `http.Unreachable(url, reason)`, `http.TimedOut(url)`, `http.Tls(url, reason)`, `http.Failed(url, reason)`. On Linux/macOS the runtime speaks HTTP/HTTPS itself (no `curl`); Windows uses WinHTTP. Streams: `client.with_timeout(ms)` -> `http.Client` (the whole request, redirects included, ends in `http.TimedOut` after `ms`; a stream fails with "timed out"; `0` = no limit; looking a host name up is not counted), `client.stream(method, url, body, headers)` -> `Int`, `client.read(id)` -> `Text`, `client.read_bytes(id, max, ms)` -> `Bytes?`, `client.state(id)` -> `Text` (`running`/`done:<status>`/`failed:<why>`), `client.status(id)` -> `Int?` and `client.header(id, name)` -> `Text?` (`Absent` until the head of the final reply is here), `client.close(id)` -> `Nothing`.
- `client.read_bytes(id, max, ms)` gives the raw bytes of a stream, NULs and all: up to `max` (at least 1, at most 8 MB at a time) as soon as there is one; empty `Bytes` when none came within `ms` (`0` = do not wait, `-1` = no limit); `Absent` when it is over and all was read (`client.state` says how it ended).
- Reply headers: `resp.headers` has lower-case names and every value sent, in order (`set-cookie` often has several); `resp.header(name)` takes the name in any case and joins several values with `", "`. They are as sent: `content-encoding: gzip` stays although the body is unpacked. `resp.url` is the address the reply came from, after redirects, without login and `#part`.
- `client.no_redirects()` -> `http.Client` gives a 3xx reply back as it is (`.status` 302, `resp.header("location")`). `client.with_max_bytes(n)` -> `http.Client`: a longer body, packed or unpacked, is `http.Failed(url, "the reply is larger than the limit of <n> bytes")` (a stream ends `failed:` with that text); `0` = the default: 512 MB, none for a stream; below 0 is fault R814. Each `with_..` and `no_redirects` returns a new client that keeps the other settings.
- `http` rules on every system (`get`, `post`, `request`, `stream`; a stream answers `failed:<reason>`): a line break in a header name, value or content type, a colon in a name, or an empty name is `http.Failed(url, "a header name or value holds a line break or a colon")` and nothing is sent; up to 10 redirects are followed (303, and 301/302 of a POST, become GET without the body; 307/308 keep method and body), and `Authorization`/`Cookie` are not sent on when the scheme, host or port changes; a body shorter than its `Content-Length`, a chunked body cut off or a bad chunk size is `http.Failed`, never a short `Pass`.
- Core HTTP/1.1 client (Linux and macOS): `Accept-Encoding: gzip` sent and the body unpacked unless you set that header yourself; streams get raw bytes. Timeouts: 10 s to connect, 30 s with no data (`http.TimedOut`). Proxies: `http_proxy`, `https_proxy`, `all_proxy`, `no_proxy` (either case, `http://[user:pass@]host:port`, CONNECT for https). `https://` needs the TLS engine of the shipped `tls` plugin: the compiler adds it by itself when a program uses `sys.http` with a url that is not visibly an `http://` literal (a program with only `http://` literals stays small; its https redirect or url is `http.Failed(.., "https needs TLS and this program was built without it ..")`); trusted roots are the bundled Mozilla set plus the PEM file named by `SSL_CERT_FILE` (the system store is not read yet). A certificate, host name or handshake failure is `http.Tls`; a TLS body that ends without close_notify is `http.Failed`. `url` userinfo (`http://user:pw@host/`) becomes Basic `Authorization`. Windows uses WinHTTP, the system proxy settings and the system certificate store; there a redirect from `https://` to `http://` and a header that WinHTTP does not take (a space in the name, a value outside Latin-1) are `http.Failed`.
- `Text(e)` and `f"{e}"` of an `http.Error` hide the values after `?` and a user name and password in the url (`https://a.test/feed?key=***`), so a key does not reach a log; the `url` that `when` binds is whole. A secret in the path itself is not hidden.
- `http.fake({url: ["a", "b"]})` answers once per request in order, then `Unreachable(url, "no fake answers left")`.
- A fake answers 200. To fake another status give a second map: `http.fake({"http://x/a": "busy"}, {"http://x/a": 503})` answers that url with `.status` 503 and `.ok` false, a `Response`, not a `Fail`; urls not named stay 200.
- `http.fake(routes, statuses, headers)` -> `http.Client`: `headers` maps a url to `"Name: value"` lines (any other line is fault R814). A 301, 302, 303, 307 or 308 with a `Location` is followed to its own route, as a real one is.
```
rule final_url(c http.Client, url Text) Text
    when c.get(url)
        Pass(resp) => resp.url + " " + resp.header("X-A").or("none")
        Fail(e) => Text(e)
    end
end

>> final_url(http.fake({"http://a/": "", "http://a/b": "hi"}, {"http://a/": 302}, {"http://a/": ["Location: /b"], "http://a/b": ["x-a: 1", "x-a: 2"]}), "http://a/") == "http://a/b 1, 2"
```
<!-- chunk: proc -->
<!-- brief: - `proc`: `sys.proc` (`proc.Runner`) or `proc.fake(routes)` -> `proc.Runner` (stdout Text or Bytes), `runner.run(cmd)` -> `proc.Result fails Text`, `runner.run_args(program, [args], timeout_ms)` -> `proc.Result fails Text` (no shell, `0` = no limit; `Fail("proc: timed out")`) (`proc.Result` has `.code Int`, `.stdout Text`, `.stderr Text`, `.stdout_bytes Bytes`, `.ok Bool`). Environment: `runner.with_env(vars)` -> `proc.Runner`, `runner.env` -> `{Text: Text}`. Streaming (no shell, stdout+stderr merged, 16 running at once, counted per fake): `runner.start(program, [args], cwd)` -> `Int`, `runner.read_line(id)` -> `Text?`, `runner.wait(id)` -> `Int?`, `runner.poll(id)` -> `Text`, `runner.read_bytes(id, max, ms)` -> `Bytes?`, `runner.state(id)` -> `Text` (`running`/`done:<code>`/`killed`/`failed:<why>`), `runner.kill(id)` -> `Nothing`, `runner.close(id)` -> `Nothing`. A program still running when yours ends is killed; `runner.start_detached(program, [args], cwd)` -> `Text fails Text` starts one that keeps running (no pipes) and gives its token; `runner.adopt(token)` -> `Int?` takes it up again, also from another program (`Absent`: it ended). Two-way pipes: `runner.start_rw(program, [args], cwd)` -> `Int`, `runner.write(id, data)` -> `Nothing fails Text`, `runner.close_input(id)` -> `Nothing`. Background file-copy jobs: `jobs.fake()` -> `jobs.Runner`, `j.copy(src, dst)` -> `Int`, `j.read(id)` -> `Text`, `j.state(id)` -> `Text`, `j.cancel(id)` -> `Nothing`, `j.close(id)` -> `Nothing`. -->
- `proc`: `sys.proc` (`proc.Runner`) or `proc.fake(routes)` -> `proc.Runner` (stdout Text or Bytes), `runner.run(cmd)` -> `proc.Result fails Text` (**uses a shell**: `cmd.exe` on Windows, `/bin/sh -c` elsewhere, so `&&`, `|`, quotes and variables in `cmd` are interpreted; `run_args` uses no shell, so pass it anything that came from outside), `runner.run_args(program, [args], timeout_ms)` -> `proc.Result fails Text` (no shell, `0` = no limit; `Fail("proc: timed out")`) (`proc.Result` has `.code Int`, `.stdout Text`, `.stderr Text`, `.stdout_bytes Bytes`, `.ok Bool`). Environment: `runner.with_env(vars)` -> `proc.Runner`, `runner.env` -> `{Text: Text}`. Streaming (no shell, stdout+stderr merged, 16 running at once, counted per fake): `runner.start(program, [args], cwd)` -> `Int`, `runner.read_line(id)` -> `Text?`, `runner.wait(id)` -> `Int?`, `runner.poll(id)` -> `Text`, `runner.read_bytes(id, max, ms)` -> `Bytes?` (its raw output, as `client.read_bytes`: empty when none came within `ms`, `Absent` at the end; from then on `event.Proc` comes for any output, not only for a whole line), `runner.state(id)` -> `Text` (`running`/`done:<code>`/`killed`/`failed:<why>`), `runner.kill(id)` -> `Nothing`, `runner.close(id)` -> `Nothing`. A program still running when yours ends is killed, with everything it started, also through its own `run_args` or `start` (not `start_detached`; on Linux and macOS not a program that left the group after its parent ended). What ends a whole tree (`run_args` and `start`, every system): the timeout, `kill` or `close` while it runs, your program ending while it runs, also by being killed or Ctrl-C (Linux and macOS since Dec 2026, within 2 s: a second process with your program's name watches over them; not what left the process group, nor a `sudo` child). A program that has ended by itself leaves what it started running, and `run_args` returns then, even if something it started still holds its output (that output is no longer read); `run(cmd)` waits for the output to close. `runner.start_detached(program, [args], cwd)` -> `Text fails Text` starts one that keeps running (no pipes) and gives its token; `runner.adopt(token)` -> `Int?` takes it up again, also from another program (`Absent`: it ended). Two-way pipes: `runner.start_rw(program, [args], cwd)` -> `Int`, `runner.write(id, data)` -> `Nothing fails Text`, `runner.close_input(id)` -> `Nothing`. Background file-copy jobs: `jobs.fake()` -> `jobs.Runner`, `j.copy(src, dst)` -> `Int`, `j.read(id)` -> `Text`, `j.state(id)` -> `Text`, `j.cancel(id)` -> `Nothing`, `j.close(id)` -> `Nothing`.
- `runner.open_default(target)` -> `Nothing fails Text` opens an `http://`, `https://` or `mailto:` address, or a file or folder that is there, with the program the system uses for it (opening a program file runs it), and never waits for it. Anything else is `Fail`. On a `proc.fake` it passes when the map holds `open_default <target>`.
- `start` / `start_rw` give 0 when the program could not start or 16 are running (`runner.state(0)` says which); one that has ended does not count, and keeps its exit code and unread output until `close`. `poll` gives whole lines while the program runs (the rest when it ends); a line over 8 MB comes in pieces, from `poll` and `read_line`. A zero byte, which Text cannot hold, comes as U+FFFD, the replacement character (also from `sys.read_line()`); for the bytes themselves use `.stdout_bytes` or `sys.stdin_bytes()`.
- Error output: `run_args` keeps what the child writes to stderr apart, in `.stderr`; `.stdout` and `.stdout_bytes` hold its normal output only (breaking, Dec 2026: they held both, mixed; a message that showed `.stdout` of a failed tool now wants `.stderr`). With `run`, stderr goes to your own program's stderr and `.stderr` is `""` (`(cmd) 2>&1` puts both in `.stdout`). On a fake `.stderr` is `""`. `start` and `start_rw` still give both, merged.
- A program that `run_args` cannot start is a `Fail` that says why, on every system: ``proc: failed to start program: `x` is not found``, `.. is not marked as a program (no execute permission; ..)` for a file that `files.write` made on Linux or macOS (it was `Pass` with code 127 and no text). To make it runnable: `files.make_runnable(p)`.
- Which program (`run_args`, `start`, `start_rw`, `start_detached`, the same on every system): a relative path (`./tool`, `bin/tool`) is meant from your program's current folder; `cwd` (relative to that folder too, `""` = the same one) only sets where the child runs, so `start("./tool", [], "sub")` runs `./tool`, not `sub/tool` (breaking on Linux and macOS, Dec 2026). A name without a folder (`git`) is looked up in `PATH`.
- Windows, a `.cmd` or `.bat` program (`npm.cmd`; the ending is needed): each argument arrives as the exact text (`%~1` in the script, `%*` for a program it calls), `%NAME%` and `&` too, or nothing is started: `run_args` and `start_detached` give a `Fail` that says why, `start` gives 0 and `state(0)` says why. Refused: a `"`, a line break or other control character (not a tab), a last `\` when the argument also has a space or a sign such as `&` or `=`, and more than 8191 characters in all. For such text start the `.exe` behind the script, or pass it in a file. What the script does with the text is its own affair (`call` and delayed expansion read it again).
- `start_detached`: the program goes on also when yours is ended by a time limit, `kill` or `close` (on Windows too, since Dec 2026), unless another tool put yours in a Windows job that lets nothing leave.
- The token (breaking, Dec 2026: `start_detached` gave Nothing) is 1 to 80 letters, digits, `:` and `-`: save it, and `adopt` it after a restart of your program. `Absent` = that program has ended, the computer restarted, the text is no token, or you may not control it; never "it runs but cannot be looked at" (fault R809), so starting it again on `Absent` is safe. Linux without `/proc`: always `Absent`.
- An adopted id: `state` is `running`, `ended` or `killed` (your `kill`), never `done:<code>`; `wait` waits, then `Absent` (no exit code); `kill` ends it and what it started (Linux and macOS: its process group); `close` and the end of your program leave it running; it has no pipes (`poll` `""`, `read_line` `Absent`, `write` `Fail`). 64 at once, apart from the 16 of `start`; one more is fault R809.
- On a fake, `start_detached` gives `fake:1`, `fake:2`, ..; `adopt` holds these until `kill` or `wait` (which ends a fake one at once), and any `<token>` that has a route `"adopt:<token>"`: `proc.fake({"adopt:svc-1": ""}).adopt("svc-1").is_hold`.
- `proc.fake(routes, {cmd: code})` gives a command a non-zero exit code (`run`, `run_args`, `start` + `wait` / `state`).
<!-- chunk: net -->
<!-- brief: - `net` (`main` only: `sys.net` or `net.fake()` -> `net.Net`; a plugin gets it as a parameter and lists `net` in `needs`): TCP and UDP with Int ids and `Bytes`; addresses are `Text` `"host:port"` (`"[::1]:80"`; port 0 on listen/bind picks one); times are ms, `0` = do not wait, `-1` = no limit (connect: 0 or less = no limit; on Windows a refused local connection takes ~2 s to report `net.Unreachable`). `n.listen(addr)` -> `Int fails net.Error`, `n.accept(listener, ms)` -> `Int fails net.Error`, `n.connect(addr, ms)` -> `Int fails net.Error`, `n.udp_bind(addr)` -> `Int fails net.Error`; `n.read(conn, max, ms)` -> `Bytes fails net.Error` (1..max bytes, at most 1 MB; empty Bytes = the peer closed); `n.write(conn, data)` -> `Nothing fails net.Error` (Text or Bytes, all of it; `TimedOut` when the peer takes nothing for 30 s, a part may be sent: close it), `n.udp_send(sock, addr, data)` -> `Nothing fails net.Error` (at most 65507 bytes); `n.udp_recv(sock, max, ms)` -> `net.Datagram fails net.Error` (`.from Text`, `.data Bytes`; cut at `max`); `n.wait([ids], ms)` -> `[Int]` the ids that would not block; `n.local_port(id)` -> `Int`, `n.peer(id)` -> `Text`, `n.close(id)` -> `Nothing`; 128 sockets at once. `net.Error`: `net.BadAddress(addr)`, `net.Unreachable(addr, reason)`, `net.TimedOut(addr)`, `net.Closed(addr)`, `net.Failed(addr, reason)`. `net.fake()` is an in-memory network private to that value. -->
- `net` (`main` only: `sys.net` or `net.fake()` -> `net.Net`; a plugin gets it as a parameter and lists `net` in `needs`): TCP and UDP with Int ids and `Bytes`; addresses are `Text` `"host:port"` (`"[::1]:80"`; port 0 on listen/bind picks one); times are ms, `0` = do not wait, `-1` = no limit (connect: 0 or less = no limit; on Windows a refused local connection takes ~2 s to report `net.Unreachable`). `n.listen(addr)` -> `Int fails net.Error`, `n.accept(listener, ms)` -> `Int fails net.Error`, `n.connect(addr, ms)` -> `Int fails net.Error`, `n.connect_start(addr)` -> `Int fails net.Error` then `n.connect_poll(id, ms)` -> `Bool fails net.Error` (does not wait to connect: `true` open, `false` still trying, a `Fail` closes the id; `wait` reports the id when poll has an answer; looking a host name up still waits), `n.udp_bind(addr)` -> `Int fails net.Error`; `n.read(conn, max, ms)` -> `Bytes fails net.Error` (1..max bytes, at most 1 MB; empty Bytes = the peer closed); `n.write(conn, data)` -> `Nothing fails net.Error` (Text or Bytes, all of it; `TimedOut` when the peer takes nothing for 30 s, a part may be sent: close it), `n.write_some(conn, data, ms)` -> `Int fails net.Error` (sends what the peer will take and says how many bytes, `0` when none in `ms`: a server keeps the rest and is not stopped by a slow reader), `n.udp_send(sock, addr, data)` -> `Nothing fails net.Error` (at most 65507 bytes); `n.udp_recv(sock, max, ms)` -> `net.Datagram fails net.Error` (`.from Text`, `.data Bytes`; cut at `max`); `n.wait([ids], ms)` -> `[Int]` the ids that would not block; `n.local_port(id)` -> `Int`, `n.peer(id)` -> `Text`, `n.close(id)` -> `Nothing`; 128 sockets at once. `net.Error`: `net.BadAddress(addr)`, `net.Unreachable(addr, reason)`, `net.TimedOut(addr)`, `net.Closed(addr)`, `net.Failed(addr, reason)`. `net.fake()` is an in-memory network private to that value.
- a `net.fake()` frees its sockets when it is dropped (no 128-socket limit across many fakes)
<!-- chunk: local -->
<!-- brief: - `local` (`main` only: `sys.local` or `local.fake()` -> `local.Local`; a plugin lists `local` in `needs`): sockets to programs of this machine, by name: a path on Linux and macOS (`"/var/run/docker.sock"`), a pipe on Windows (`"\\\\.\\pipe\\docker_engine"`). The calls, times and errors are those of `net`: `l.listen(name)` -> `Int fails net.Error`, `l.accept(listener, ms)` -> `Int fails net.Error`, `l.connect(name, ms)` -> `Int fails net.Error`, `l.read(conn, max, ms)` -> `Bytes fails net.Error`, `l.write(conn, data)` -> `Nothing fails net.Error`, `l.write_some(conn, data, ms)` -> `Int fails net.Error`, `l.wait([ids], ms)` -> `[Int]`, `l.close(id)` -> `Nothing`; `ev.watch_local(l, id)` -> `Nothing`, the event is `event.Net(id)`. A local socket can be full control of the machine (Docker): pass it on with care. -->
- `local` (`main` only: `sys.local` or `local.fake()` -> `local.Local`; a plugin lists `local` in `needs`): sockets to programs of this machine, by name: a path on Linux and macOS (`"/var/run/docker.sock"`), a pipe on Windows (`"\\\\.\\pipe\\docker_engine"`). Each call means what the `net` call of that name means (times, 1 MB a read, empty Bytes = the other side closed, 30 s for `write`), with `net.Error` and the name where the address goes: `l.listen(name)` -> `Int fails net.Error`, `l.accept(listener, ms)` -> `Int fails net.Error`, `l.connect(name, ms)` -> `Int fails net.Error`, `l.read(conn, max, ms)` -> `Bytes fails net.Error`, `l.write(conn, data)` -> `Nothing fails net.Error`, `l.write_some(conn, data, ms)` -> `Int fails net.Error`, `l.wait([ids], ms)` -> `[Int]`, `l.close(id)` -> `Nothing`; `ev.watch_local(l, id)` -> `Nothing`, the event is `event.Net(id)`.
- **A local socket can be full control of the machine**: whoever may write to Docker's can start any program as the administrator. Give `local.Local` only to code that may do that.
- Names: at most 103 bytes on Linux and macOS and for a fake (any text); on Windows it starts with `\\.\pipe\` (in a string `"\\\\.\\pipe\\name"`), else `net.BadAddress`. Nobody listens: `net.Unreachable`.
- `listen` makes a name that only this user can open (the administrator can too) and takes it away at `close`. A name that is there already is `net.Failed(name, "the name is already in use")`, also a socket file left by a program that was killed: nothing is removed for you, so remove it yourself (`files.remove(name)`) when you know that nobody listens.
- Ids are in one table with those of `net` (128 in all) but belong to who made them: `n.read` on an id of `sys.local` is `net.Failed`, and the reverse.
<!-- chunk: signal -->
<!-- brief: - `signal` (clean shutdown): `w = sys.signals` (`signal.Watch`; or `signal.fake()` -> `signal.Watch`) installs handlers for SIGINT and SIGTERM (Windows: Ctrl-C, Ctrl-Break, window close) only when evaluated; `w.requested()` -> `Bool` (sticky), `w.wait(ms)` -> `Bool` (`-1` = no limit), `w.reason()` -> `Text` (`""`, `SIGINT`, `SIGTERM`, `CTRL_C`, `CTRL_BREAK`, `CLOSE`, `STOP`), `w.trigger(name)` -> `Nothing` (how a fake gets a stop; on the real one the program asks itself). The first request only sets the flag; a second one while it is pending ends the program at once. A plugin takes `signal.Watch` and lists `signal` in `needs`. -->
- `signal` (clean shutdown): `w = sys.signals` (`signal.Watch`; or `signal.fake()` -> `signal.Watch`) installs handlers for SIGINT and SIGTERM (Windows: Ctrl-C, Ctrl-Break, window close) only when evaluated; `w.requested()` -> `Bool` (sticky), `w.wait(ms)` -> `Bool` (`-1` = no limit), `w.reason()` -> `Text` (`""`, `SIGINT`, `SIGTERM`, `CTRL_C`, `CTRL_BREAK`, `CLOSE`, `STOP`), `w.trigger(name)` -> `Nothing` (how a fake gets a stop; on the real one the program asks itself). The first request only sets the flag; a second one while it is pending ends the program at once. A plugin takes `signal.Watch` and lists `signal` in `needs`.
<!-- chunk: event -->
<!-- brief: - `event` (one wait for a window, sockets, programs, a stop request and timers): `ev = sys.events` (`event.Loop`) or `event.fake(clock)` -> `event.Loop` (watches fakes, moves the fake clock, never sleeps); `ev.watch_net(n, id)` -> `Nothing`, `ev.watch_proc(runner, id)` -> `Nothing`, `ev.watch_signal(w)` -> `Nothing`, `ev.watch_ui(u)` -> `Nothing`, `ev.watch(id)` -> `Nothing` (a native plugin's event source), each with its reverse `ev.unwatch_net(n, id)`, `ev.unwatch_local(l, id)`, `ev.unwatch_proc(runner, id)`, `ev.unwatch(id)` -> `Nothing`; `ev.timer(ms)` -> `Int` (repeats), `ev.timer_once(ms)` -> `Int`, `ev.cancel(id)` -> `Nothing`, `ev.next(ms)` -> `event.Event` (`-1` = no limit, `0` = do not wait). -->
<!-- brief: - Cases: `event.Net(id)`, `event.Proc(id)`, `event.Timer(id)`, `event.Stop`, `event.Idle` (time ran out), `event.Ui(text)`, `event.Plugin(id, count)`. Take what is there (`n.read`, `runner.poll`), or the same event comes again (not ready to take it: unwatch it, and watch it again later); a failure is the value of that call. In a test a device is `id = ev.fake_source()` with `ev.fake_post(id, count)` / `ev.fake_post_in(id, count, ms)`. -->
- `event` (one wait for everything): `ev = sys.events` (type `event.Loop`; a helper takes `ev event.Loop`, a plugin lists `event` in `needs`). Say what to watch: `ev.watch_net(n, id)` -> `Nothing` (a listener, connection, UDP socket, or a `connect_start` that is under way), `ev.watch_local(l, id)` -> `Nothing` (the same for a socket of `local`), `ev.watch_proc(runner, id)` -> `Nothing` (from `start`, `start_rw` or `adopt`), `ev.watch_signal(w)` -> `Nothing`, `ev.watch_ui(u)` -> `Nothing` (after `u.open`; then do not call `u.step` too), `ev.watch(id)` -> `Nothing` (an event source of a native plugin, by the id the plugin gives; an id no open handle has is fault R814), `ev.timer(ms)` -> `Int` (every `ms`, 1 or more, until it is cancelled; gives its id), `ev.timer_once(ms)` -> `Int` (one event after `ms`, 0 or more, then it is gone: a timeout). Then `ev.next(ms)` -> `event.Event` sleeps, using no processor time, until one of them has something, or `ms` is up (`0` = do not wait, `-1` = no limit).
- `event.Event` cases: `event.Net(id)`, `event.Proc(id)`, `event.Timer(id)`, `event.Stop` (a stop request, once), `event.Idle` (the time ran out), `event.Ui(text)` (the texts of `u.step`: `quit`, `key:a`, `tick`, ..), `event.Plugin(id, count)` (a plugin's source: `count` things have happened since its last event). An event says that a call will not wait; the program makes that call (`n.accept`, `n.read`, `runner.poll`), and a failure is the value of that call, never an event.
- `Net(id)` comes again as long as there is something to read or accept, `Proc(id)` as long as a whole line is there or, after the end, any output, and once for the end itself. So take what is there, or `next` gives the same event at once. A closed id is no longer watched; an id that was never open is reported once. Sources take turns. A timer that was missed is not made up for.
- `ev.cancel(id)` -> `Nothing` ends a timer: no `Timer(id)` comes any more, also one that is due. Cancelling twice, or one that has fired, is harmless; an id this loop never gave is fault R814. An id is never given twice.
- `ev.unwatch_net(n, id)` -> `Nothing`, `ev.unwatch_local(l, id)` -> `Nothing`, `ev.unwatch_proc(runner, id)` -> `Nothing` and `ev.unwatch(id)` -> `Nothing` stop watching without closing: for a program that must not read yet (it still owes that client an answer). Nothing is lost: what waits is reported when it is watched again, and a plugin source goes on counting. Unwatching what is not watched, or is closed, is harmless.
- `event.fake(clock)` -> `event.Loop` (`clock` from `time.fake_clock`) watches fakes only and moves that clock instead of waiting, so a test needs no sleep; with `-1` and nothing that can happen it gives `event.Idle`. `next(-1)` with nothing watched and no timer is fault R814.
- A device in a test (only on `event.fake`; on `sys.events` each is fault R814): `ev.fake_source()` -> `Int` gives a source for `ev.watch(id)`, `ev.fake_post(id, count)` -> `Nothing` says that `count` more things have happened, `ev.fake_post_in(id, count, ms)` -> `Nothing` that they will have once the fake clock has moved on `ms`. `next` then gives `event.Plugin(id, count)`, the sum since the last one, also of what was posted before `watch`. A `count` below 1, `ms` below 0 or another id is R814. At one instant timers come first, by id, then posts, by source id. A plugin's own fake keeps what arrives in a `Cell` and calls `ev.fake_post`.
```
rule count_lines(ev event.Loop, r proc.Runner, id Int) Int
    ev.watch_proc(r, id)
    lines = 0
    while r.state(id) == "running"
        when ev.next(-1)
            event.Proc(p) => lines += r.poll(p).lines.len
            _ => Nothing
        end
    end
    lines + r.poll(id).lines.len
end

rule listed() Int
    r = proc.fake({"list": "one\ntwo\n"})
    id = r.start("list", [Text](), "")
    n = count_lines(event.fake(time.fake_clock(0)), r, id)
    r.close(id)
    n
end

>> listed() == 2
```
<!-- chunk: dialogs -->
<!-- brief: - `dialogs` (`main` only: `sys.dialogs`, a `dialogs.Picker`; a helper takes `d dialogs.Picker`; a plugin cannot; `use dialogs` for the fake): `d.open_file(title, exts)` -> `Text?` and `d.save_file(title, default_name, exts)` -> `Text?` and `d.pick_folder(title)` -> `Text?` (`Absent` = cancelled), `d.open_files(title, exts)` -> `[Text]` (empty = cancelled), `d.available()` -> `Bool`; `exts` is a list of extensions without the dot, `[]` = all files. Linux and macOS use `zenity`, `kdialog` or `osascript` when installed, else every call is cancelled. Fake: `dialogs.fake({"open": [..], "save": [..], "folder": [..], "files": [..]})` answers each call from the next entry of its key (none left = cancelled; `"files"` gives its whole list on the first `open_files`), `"unavailable": []` makes `available()` false; `dialogs.fake(routes)` -> `dialogs.Picker`. -->
- `dialogs` (`main` only: `sys.dialogs`, a `dialogs.Picker`; a helper takes `d dialogs.Picker`; a plugin cannot; `use dialogs` for the fake): `d.open_file(title, exts)` -> `Text?` and `d.save_file(title, default_name, exts)` -> `Text?` and `d.pick_folder(title)` -> `Text?` (`Absent` = cancelled), `d.open_files(title, exts)` -> `[Text]` (empty = cancelled), `d.available()` -> `Bool`; `exts` is a list of extensions without the dot, `[]` = all files. Linux and macOS use `zenity`, `kdialog` or `osascript` when installed, else every call is cancelled. Fake: `dialogs.fake({"open": [..], "save": [..], "folder": [..], "files": [..]})` answers each call from the next entry of its key (none left = cancelled; `"files"` gives its whole list on the first `open_files`), `"unavailable": []` makes `available()` false; `dialogs.fake(routes)` -> `dialogs.Picker`.
<!-- chunk: hash -->
<!-- brief: - `hash`: `sha1`/`sha256`/`sha384`/`sha512(x)` -> hex `Text`; `hmac_sha1`/`hmac_sha256`/`hmac_sha384`/`hmac_sha512(k, m)` -> hex `Text`; `*_raw(...)` -> `Bytes`; `pbkdf2_sha256(pw, salt, n, len)`, `same(a, b)`. -->
- `hash`: `hash.sha1(x)` -> `Text`, `hash.sha256(x)` -> `Text`, `hash.sha384(x)` -> `Text`, `hash.sha512(x)` -> `Text`, `hash.hmac_sha1(key, msg)` -> `Text`, `hash.hmac_sha256(key, msg)` -> `Text`, `hash.hmac_sha384(key, msg)` -> `Text`, `hash.hmac_sha512(key, msg)` -> `Text`; raw `Bytes` digests: `hash.sha1_raw(x)` -> `Bytes`, `hash.sha256_raw(x)` -> `Bytes`, `hash.sha384_raw(x)` -> `Bytes`, `hash.sha512_raw(x)` -> `Bytes`, `hash.hmac_sha1_raw(key, msg)` -> `Bytes`, `hash.hmac_sha256_raw(key, msg)` -> `Bytes`, `hash.hmac_sha384_raw(key, msg)` -> `Bytes`, `hash.hmac_sha512_raw(key, msg)` -> `Bytes`; `x`, `key` and `msg` are Text or Bytes.
- `hash.pbkdf2_sha256(password, salt, rounds, len)` -> `Text` (hex of `len` bytes) and `hash.pbkdf2_sha256_raw(password, salt, rounds, len)` -> `Bytes`: `rounds` or `len` below 1 faults (R814), `len` above 1048576 faults (R809). `hash.same(a, b)` -> `Bool` compares Text or Bytes in constant time (use it for secrets); different lengths are false.
- `hash.start(kind)` -> `hash.State`, `hash.start_hmac(kind, key)` -> `hash.State`, `hash.add(state, data)` -> `hash.State`, `hash.done(state)` -> `Text`, `hash.done_raw(state)` -> `Bytes`: a hash taken in pieces; `kind` is `"sha1"`, `"sha256"`, `"sha384"` or `"sha512"` (another faults R814). A `hash.State` is a plain value: write `st = hash.add(st, chunk)` (dropping the result is an error); no `==`, `in`, map key, set item or JSON.
<!-- chunk: math -->
<!-- brief: - `math` (`use math`): `math.pow(x, y)` -> `Float`, `math.sqrt(x)` -> `Float`, `math.exp(x)` -> `Float`, `math.log(x)` -> `Float`, `math.log10(x)` -> `Float`, `math.log2(x)` -> `Float`, `math.sin(x)` -> `Float`, `math.cos(x)` -> `Float`, `math.tan(x)` -> `Float`, `math.asin(x)` -> `Float`, `math.acos(x)` -> `Float`, `math.atan(x)` -> `Float`, `math.atan2(y, x)` -> `Float`, `math.abs(x)` -> `Float`, `math.min_f(a, b)` -> `Float`, `math.max_f(a, b)` -> `Float`, `math.clamp_f(x, lo, hi)` -> `Float`, `math.pi()` -> `Float`, `math.e()` -> `Float`; Int: `math.floor(x)` -> `Int`, `math.ceil(x)` -> `Int`, `math.round(x)` -> `Int`, `math.abs_int(x)` -> `Int`, `math.min_i(a, b)` -> `Int`, `math.max_i(a, b)` -> `Int`, `math.clamp_i(x, lo, hi)` -> `Int`. Int arguments widen to Float. Never NaN: sqrt of a negative, log of <= 0, asin/acos outside -1..1, a NaN `pow`, `pow(0, negative)` and `clamp` with lo > hi fault R814; an infinite result faults R806; an Int that does not fit (`floor`/`ceil`/`round`, `abs_int` of the minimum) faults R801. -->
- `math` (`use math`): `math.pow(x, y)` -> `Float`, `math.sqrt(x)` -> `Float`, `math.exp(x)` -> `Float`, `math.log(x)` -> `Float`, `math.log10(x)` -> `Float`, `math.log2(x)` -> `Float`, `math.sin(x)` -> `Float`, `math.cos(x)` -> `Float`, `math.tan(x)` -> `Float`, `math.asin(x)` -> `Float`, `math.acos(x)` -> `Float`, `math.atan(x)` -> `Float`, `math.atan2(y, x)` -> `Float`, `math.abs(x)` -> `Float`, `math.min_f(a, b)` -> `Float`, `math.max_f(a, b)` -> `Float`, `math.clamp_f(x, lo, hi)` -> `Float`, `math.pi()` -> `Float`, `math.e()` -> `Float`; Int: `math.floor(x)` -> `Int`, `math.ceil(x)` -> `Int`, `math.round(x)` -> `Int`, `math.abs_int(x)` -> `Int`, `math.min_i(a, b)` -> `Int`, `math.max_i(a, b)` -> `Int`, `math.clamp_i(x, lo, hi)` -> `Int`. Int arguments widen to Float. Never NaN: sqrt of a negative, log of <= 0, asin/acos outside -1..1, a NaN `pow`, `pow(0, negative)` and `clamp` with lo > hi fault R814; an infinite result faults R806; an Int that does not fit (`floor`/`ceil`/`round`, `abs_int` of the minimum) faults R801.
<!-- chunk: bits -->
<!-- brief: - `bits` (`use bits`): `bits.and(a, b)` -> `Int`, `bits.or(a, b)` -> `Int`, `bits.xor(a, b)` -> `Int`, `bits.not(a)` -> `Int`, `bits.shl(a, n)` -> `Int`, `bits.shr(a, n)` -> `Int` on the 64 bits of an Int (two's complement); `shl` wraps and never faults on overflow, `shr` is logical (zero fill, `bits.shr(-1, 63) == 1`); a shift count `n` outside 0..63 faults R814. Wrapping: `bits.add(a, b)` -> `Int`, `bits.sub(a, b)` -> `Int`, `bits.mul(a, b)` -> `Int` never fault (for hashes and random numbers; 32-bit work is `bits.and(x, 0xffffffff)` after each step). Unsigned: `bits.u_less(a, b)` -> `Bool`, `bits.u_div(a, b)` -> `Int`, `bits.u_rem(a, b)` -> `Int` (`b` 0 faults R802), `bits.u_text(a)` -> `Text` (`"18446744073709551615"` for -1), `bits.u_int(digits)` -> `Int?` (1 to 20 digits, no sign; `Absent` when over the 64 bits). `bits.from_float(x)` -> `Int` is the 64 bits of a Float and `bits.to_float(n)` -> `Float` the way back (bits of an infinity or not a number fault R806; a Float has no negative zero, so `0x8000000000000000` gives `0.0`); a 32-bit float goes through a `Buffer` (`set_float32_le`, then `uint32_le`). -->
<!-- brief: ``` -->
<!-- brief: use bits -->
<!-- brief: rule low_byte(x Int) Int -->
<!-- brief:     bits.and(bits.shr(x, 8), 0xff) -->
<!-- brief: end -->
<!-- brief: ``` -->
- `bits` (`use bits`): `bits.and(a, b)` -> `Int`, `bits.or(a, b)` -> `Int`, `bits.xor(a, b)` -> `Int`, `bits.not(a)` -> `Int`, `bits.shl(a, n)` -> `Int`, `bits.shr(a, n)` -> `Int` on the 64 bits of an Int (two's complement); `shl` wraps and never faults on overflow, `shr` is logical (zero fill, `bits.shr(-1, 63) == 1`); a shift count `n` outside 0..63 faults R814. Wrapping: `bits.add(a, b)` -> `Int`, `bits.sub(a, b)` -> `Int`, `bits.mul(a, b)` -> `Int` never fault (for hashes and random numbers; 32-bit work is `bits.and(x, 0xffffffff)` after each step). Unsigned: `bits.u_less(a, b)` -> `Bool`, `bits.u_div(a, b)` -> `Int`, `bits.u_rem(a, b)` -> `Int` (`b` 0 faults R802), `bits.u_text(a)` -> `Text` (`"18446744073709551615"` for -1), `bits.u_int(digits)` -> `Int?` (1 to 20 digits, no sign; `Absent` when over the 64 bits). `bits.from_float(x)` -> `Int` is the 64 bits of a Float and `bits.to_float(n)` -> `Float` the way back (bits of an infinity or not a number fault R806; a Float has no negative zero, so `0x8000000000000000` gives `0.0`); a 32-bit float goes through a `Buffer` (`set_float32_le`, then `uint32_le`).
```
use bits
rule low_byte(x Int) Int
    bits.and(bits.shr(x, 8), 0xff)
end
```
```
use bits

rule fnv32(b Bytes) Int
    h = 0x811c9dc5
    each i from 0..b.len
        h = bits.and(bits.mul(bits.xor(h, b[i]), 0x01000193), 0xffffffff)
    end
    h
end

>> hex.text(fnv32(Bytes("foobar")), 8) == "bf9cf968"
```
- Hex literals: `0x` and 1 to 16 hex digits is an `Int` (`0xff`, `0xFFFF_FFFF`) wherever an Int literal is; the digits are its 64 bits, so `0xffffffffffffffff` is -1 and `0x8000000000000000` the lowest Int; there is no `0X`, `0b` or `0o`, and a method needs brackets (`(0xff).abs`).
<!-- chunk: ai -->
<!-- brief: - `ai`: `ai.fake(replies)` -> `ai.Model`, `sys.model`, `model.ask<T>(prompt)` -> `T fails ai.Error` (`<T>` is required; T a choice, Text, Int, Float, Bool, list, map or record; the reply is checked against T like `json.parse<T>`, and a wrong shape is `ai.BadReply`), `ai.Unavailable(reason)`, `ai.BadReply(reason, reply)`. -->
- `ai`: `ai.fake(replies)` -> `ai.Model`, `sys.model`, `model.ask<T>(prompt)` -> `T fails ai.Error` (`<T>` is required; T a choice, Text, Int, Float, Bool, list, map or record; the reply is checked against T like `json.parse<T>`, and a wrong shape is `ai.BadReply`), `ai.Unavailable(reason)`, `ai.BadReply(reason, reply)`.
- `model.asked` -> `[Text]` is every prompt a fake model was asked, in order.
<!-- chunk: gzip -->
<!-- brief: - `gzip.pack(b)` -> `Bytes` and `gzip.unpack(b, max)` -> `Bytes fails gzip.Error` (`gzip.BadData(reason)` for corrupt or cut-short data, `gzip.TooBig(reason)` when the result would exceed `max` bytes; multi-member files read; `pack` is deterministic; `pack_deflate`/`unpack_deflate` raw deflate, `pack_zlib`/`unpack_zlib` zlib). -->
- `gzip.pack(b)` -> `Bytes` and `gzip.unpack(b, max)` -> `Bytes fails gzip.Error` (`gzip.BadData(reason)` for corrupt or cut-short data, `gzip.TooBig(reason)` when the result would exceed `max` bytes; multi-member files read; `pack` is deterministic).
- `gzip.pack_deflate(b)` -> `Bytes`, `gzip.unpack_deflate(b, max)` -> `Bytes fails gzip.Error` (raw deflate); `gzip.pack_zlib(b)` -> `Bytes`, `gzip.unpack_zlib(b, max)` -> `Bytes fails gzip.Error` (zlib, Adler-32); errors as `gzip.unpack`; nothing may follow the stream.
<!-- chunk: env -->
<!-- brief: - `sys.vars` -> `env.Env` (`.get(name)` -> `Text?`, same as `sys.env`; a helper takes `e env.Env`, a plugin lists `env` in `needs`), `env.fake(vars)` -> `env.Env` (`env.fake({"HOME": "/h"})` is a read-only fake; `env` is now a module name). -->
- `sys.vars` -> `env.Env` (`.get(name)` -> `Text?`, same as `sys.env`; a helper takes `e env.Env`, a plugin lists `env` in `needs`), `env.fake(vars)` -> `env.Env` (`env.fake({"HOME": "/h"})` is a read-only fake; `env` is now a module name).
<!-- chunk: keyring -->
<!-- brief: - `sys.secrets` -> `keyring.Keyring`: the right to use the system's secret store (passwords, API keys), for the `secrets` plugin: `st = secrets.open(sys.secrets)?`. It has no methods; a helper takes `k keyring.Keyring`, a plugin lists `keyring` in `needs`. `keyring.fake()` -> `keyring.Keyring` never reaches the real store. -->
- `sys.secrets` -> `keyring.Keyring`: the right to use the system's secret store (passwords, API keys), for the `secrets` plugin: `st = secrets.open(sys.secrets)?`. It has no methods; a helper takes `k keyring.Keyring`, a plugin lists `keyring` in `needs`. `keyring.fake()` -> `keyring.Keyring` never reaches the real store.
<!-- chunk: sound -->
<!-- brief: - `sys.audio` -> `sound.Out`, `sys.mic` -> `sound.Mic`, `sys.midi` -> `sound.Midi` (`main` only): the rights to play sound, to use the microphone and to use the MIDI ports, for a plugin that does it. They have no methods; a helper takes `o sound.Out`, a plugin lists `audio`, `mic` or `midi` in `needs`. `sound.fake_out()` -> `sound.Out`, `sound.fake_mic()` -> `sound.Mic`, `sound.fake_midi()` -> `sound.Midi` never reach a device. -->
- `sys.audio` -> `sound.Out`, `sys.mic` -> `sound.Mic`, `sys.midi` -> `sound.Midi` (`main` only): the rights to play sound, to use the microphone and to use the MIDI ports, for a plugin that does it. They have no methods; a helper takes `o sound.Out`, a plugin lists `audio`, `mic` or `midi` in `needs`. `sound.fake_out()` -> `sound.Out`, `sound.fake_mic()` -> `sound.Mic`, `sound.fake_midi()` -> `sound.Midi` never reach a device.
<!-- chunk: ui -->
<!-- brief: - **`ui` is now a capability (breaking):** `sys.ui` (type `ui.Ui`, `main` only; a helper takes `u ui.Ui`; a plugin gets a `ui.Ui` only as a parameter and lists `ui` in `needs`, like `net`) and `u = ui.fake(screens)` for tests; every former module call `ui.rect(..)` is now `u.rect(..)` and a module call is an error (except pure `ui.text_width`, `ui.text_fit`, `ui.font_metrics`); `dialogs` was already `sys.dialogs`. The fake and real windows work on Windows, Linux (X11) and macOS (Cocoa). -->
- **`ui` is now a capability (breaking):** `sys.ui` (type `ui.Ui`, `main` only; a helper takes `u ui.Ui`; a plugin gets a `ui.Ui` only as a parameter and lists `ui` in `needs`, like `net`) and `u = ui.fake(screens)` for tests; every former module call `ui.rect(..)` is now `u.rect(..)` and a module call is an error (except pure `ui.text_width`, `ui.text_fit`, `ui.font_metrics`); `dialogs` was already `sys.dialogs`. The fake and real windows work on Windows, Linux (X11) and macOS (Cocoa).
- `ui.Ui` methods (checked by the compiler; a colour is an Int `0xRRGGBB`, e.g. `0xff0000` is red): `u.open(title, w, h)` -> `Bool`, `u.step(ms)` -> `Text` (`""` when none arrived in `ms`, never `Absent`: `quit`, `key:<name>`, `keyup:<name>`, `click:x,y`, `dclick:x,y`, `rclick:x,y`, `move:x,y`, `drag:x,y`, `up:x,y`, `leave`, `resize:w,h`, `drop:<path>`, `text:<typed characters>`, `scroll:n` (wheel notches, positive = towards you), `scale:percent` (a resizable window changed display scale), `paste:<text>` (after Ctrl+V; a long paste comes in several events), `tick`; a second window's events start with `w<id>:`, and `w<id>:close` says the user closed it); drawing: `u.clear(color)` -> `Nothing`, `u.rect(x, y, w, h, color)` -> `Nothing`, `u.box(x, y, w, h, radius, color)` -> `Nothing`, `u.glyph(x, y, scale, color, rows)` -> `Nothing`, `u.line(x1, y1, x2, y2, thickness, color)` -> `Nothing`, `u.clip(x, y, w, h)` -> `Nothing`, `u.unclip()` -> `Nothing`, `u.draw_text(x, y, px, fg, bg, bold, txt)` -> `Nothing`, `u.draw_image(x, y, w, h, pixels)` -> `Nothing`, `u.present()` -> `Nothing`, `u.resizable()` -> `Nothing`; clipboard: `u.clip_set(txt)` -> `Bool`, `u.clip_get()` -> `Text`; measuring: `ui.text_width(txt, px, bold)` -> `Int`, `ui.text_fit(txt, px, bold, max_w)` -> `Int`, `ui.font_metrics(px, bold)` -> `[Int]` (use `ui.*` in pure helpers or `u.*` when you have `u ui.Ui`); window: `u.geometry()` -> `[Int]`, `u.screens()` -> `[Int]`, `u.fit(x, y, w, h)` -> `[Int]`, `u.place(x, y, w, h, maximized)` -> `Bool`, `u.win_open(title, w, h)` -> `Int`, `u.win_close(id)` -> `Nothing`, `u.target(id)` -> `Bool`, `u.mods()` -> `Int` (1 shift, 2 ctrl, 4 alt), `u.tick(ms)` -> `Nothing`; tests: `ui.fake(screens)` -> `ui.Ui`, `u.fake_event(txt)` -> `Nothing` (a `key:` or `keyup:` no window sends faults R814), `u.fake_mods(n)` -> `Nothing`, `u.fake_pixel(x, y)` -> `Int`.
- Real windows on Linux and macOS: `sys.ui` opens real windows on Linux (X11, also under XWayland; Wayland-only desktops are not supported) and macOS (Cocoa) with the same calls, event texts and key names as Windows. Linux loads `libX11.so.6` with `dlopen` at run time (no X11 headers or libraries to build against; `hua.sh` links `-ldl`); with no libX11, no `DISPLAY` or an unreachable one `u.open` answers false and stderr gets one line `hua: ui window not opened: <reason>`. macOS reaches AppKit and CoreGraphics through the Objective-C runtime, also loaded at run time (no `-framework` flags). `u.draw_image(x, y, w, h, pixels Bytes)`: `w * h` pixels of 4 bytes (red, green, blue, alpha; rows from the top; alpha 0 = clear), no image plugin needed; a buffer shorter than `w * h * 4` draws nothing; on the fake it lands in what `u.fake_pixel` reads. Every system draws `clear`, `rect`, `box`, `glyph`, `draw_text` and `draw_image` into the same software surface, so the pixels are the same on all three. Differences from Windows: no `drop:` events yet; typed text covers Latin and Unicode keysyms (no input methods or dead keys on Linux); on macOS Command counts as Ctrl; X11 has one screen (`_NET_WORKAREA`), the clipboard lives only while the program runs and very large text is refused (no INCR); `scale:` comes from `Xft.dpi` (macOS always 100, AppKit scales the picture); dragging a window edge on macOS pauses the program until released.
- Keys, the same on every system: `key:<name>` when a key goes down and again while it is held, `keyup:<name>` once when it comes up (or the window loses the keyboard), `text:<characters>` after the `key:` that typed them. A second window gets all of them, and `paste:`.
  - Named keys: `TAB` `ENTER` `ESC` `SPACE` `BACKSPACE` `DELETE` `INSERT` `UP` `DOWN` `LEFT` `RIGHT` `HOME` `END` `PGUP` `PGDN` `F1` `F2` `F3` `F4` `F5` `F6` `F7` `F8` `F9` `F10` `F11` `F12` `SHIFT` `CTRL` `ALT`, plus `SHIFT_TAB`, `SHIFT_ENTER`, `CTRL_ENTER`. They never take another prefix: Ctrl+Left is `key:LEFT` with `u.mods()` 2.
  - Character keys: the character typed without Shift, `key:a`, `key:1`, `key:=` (Shift+a is `key:a` then `text:A`). With Ctrl or Alt held: `key:CTRL_S`, `key:ALT_F`, `key:CTRL_ALT_T`, `key:CTRL_1`, never followed by `text:`. AltGr, and Option on a Mac, that types a character is plain typing. The number pad sends the same names. `keyup:` has the bare name: `keyup:s` after `key:CTRL_S`.
  - Shift alone sends `key:SHIFT`, so "press any key" should skip `SHIFT`, `CTRL` and `ALT`. Ctrl+V sends `key:CTRL_V`, then `paste:`. Command counts as Ctrl. Do not bind Alt+letter for the Mac. Caps Lock, the Windows key and F13 up send nothing.
- `u.fake_pixel` also reads what `u.rect`, `u.box`, `u.line`, `u.glyph` and `u.clear` drew.
- Smooth shapes and clipping: `u.box` corners and `u.line` (round ends, from pixel to pixel) are smooth; a filled circle of radius `r` is `u.box(cx - r, cy - r, 2 * r, 2 * r, 2 * r, color)`. `u.clip(x, y, w, h)` keeps every later drawing call inside that rectangle until `u.unclip()`; clips nest, each cut to the one outside it; `u.clear` and `u.target` drop them all. The pointer is reported as `move:x,y` and `leave` events from `u.step`.
<!-- chunk: commands -->
<!-- brief: - `hua help` (also `hua --help`, `hua fm --tools`) lists every command with its flags, one line each. -->
- `hua help` / `hua --help` / `hua fm --tools`: this list. Exit codes: 0 ok, 1 failed or refused, 2 usage, unknown command, or unknown flag, 3 ambiguous, incomplete, untracked, or unknown topic (such as field `impact` or `fm --topic`), 124 an example timed out in `hua test` (the run stops there).
- `hua check <file> [-v] [--timings] [--strict]`: type-check the program and its `>>` examples; with warnings it says `checked, with N warnings` (still exit 0), and `--strict` makes any warning exit 1.
- `hua test <file|folder> [--recursive] [-v] [--timings] [--fuzz] [--allow-slow]`: run the `>>` examples (a folder: every .hua file in it; `--recursive` (`-r`) also its subfolders). `hua testlist <folder> [--recursive]`: the files `hua test <folder>` would run, one per line. Each `>>` example has a time limit, so a loop that never ends stops the run: `HUA_TEST_TIMEOUT=<seconds>` (default 30, `0` = none; `hua patch` uses it too).
- `hua run <file> [-v] [-- args]`: build and run (exits with the program's code). `hua build <file> [-v] [-o out] [-Gui]`: build a program.
- `hua fm [file] [--brief] [--topic a,b] [--with-core] [--list] [--tools] [--builtins] [--for "words"]`: the manual (`file` selects Core plus chunks matched approximately by tokens in `file`; `--list` names the topics, `--builtins` dumps every built-in signature the checker knows, and `--for "split words trim"` returns the chunks the space-separated words name, by topic or by method name; when nothing matches it says so and exits 3).
- `hua outline <file> [--project] [--with-tests] [--include-plugins]`: signatures with line numbers.
- `hua context <file> <rule|CONST> [--type] [--no-core] [--entry app.hua] [--key k]` or `hua context --project <entry>`: a rule with its types, callees, callers, tests.
- `hua slice <file> <rule>...`: only those rules with their `>>` lines. `hua impact <entry> <symbol>`: every definition and use as `file:line` (`NOT TRACKED` with exit 3 on record fields).
- `hua deps <file>`: the modules it uses and the names it takes from each. `hua search <word> [folder]`: whole-word matches, `file:line rule`.
- `hua status [folder] [--recursive]`: files, rules, examples, the entry, the module root when a `hua.toml` marks one, the test result. `hua new <name> [folder]`: a module and a test file that pass.
- `hua diagnose <file> [--rule <name>] [--all]`: runs the `>>` examples and groups the failures by rule, likeliest culprit first (call, expected, actual, source, callees whose examples pass, callers that also fail); about 3 KB, `--rule` one rule, `--all` no limit. Read-only; exits 0 when all examples pass, 1 when examples fail (or 3 if the project search also skipped files), and prints a first line `INCOMPLETE: ...` when files were skipped. A failing `hua test` ends with the line `hint: run hua diagnose <file> to group failures by rule`.
- `hua patch <file> <rule> (--stdin|--body-file f|--remove|--line old new) [--add] [--no-test] [--no-fuzz] [--strict] [--allow-slow] [--allow-fewer-tests] [--entry app.hua] [--root dir] [--verbose]`: replace or add one item after check and tests. `--strict` rejects the patch on a fuzz fault (default WARN) or on any checker warning in the patched program (as `hua check --strict` counts them). Output is compact: counts, failures, fuzz and diff lines, the result line; a rejected patch starts with `PATCH REJECTED` and shows the `>>` line under each FAIL; `--verbose` adds a PASS line per example.
- `hua patch --batch plan.json [--root dir]`: several items at once, all or none. A JSON plan is `{"edits":[{"file":"client.hua","target":"double","add":true,"body":"rule double(x Int) Int\n    x * 2\nend"}]}` (each edit needs `target`; `file`, `body`, `add`, `remove` are optional). The plain-text form is a line `=== client.hua triple --add` (or `--remove`) followed by the source up to the next `===`. A relative `file` is looked up in the entry's folder (`--entry`, or a file named before `--batch`), else the plan's folder, else where you run; `--root dir` does not resolve names, it refuses any file outside `dir`. `hua patch <file> --delete <rule> [--root dir]`: remove an unused rule.
- `hua rename <file> <old|Type.field> <new>`: project-wide, compile-checked. `hua fmt <file> [--check|--stdout]`: whitespace only.
- `hua version`, `hua pin <plugin folder>`, `hua trust <plugin folder>`, `hua toolchain [status|path]`, `hua mcp [--root <dir>] [--allow-self-patch]` (an uncaught runtime fault exits the server; a new server starts with an empty cache). In `hua mcp` only, the FM core comes with the first `hua_context` reply of a session and is left out afterwards; `core: true` asks for it again, and a new `initialize` starts a new session. `hua context` on the command line always includes it unless `--no-core`.
<!-- chunk: tools -->
<!-- brief: - Tools: `outline [--project]`, `context`, `impact`, `patch`, `fm --list` / `--topic` / `--brief`, `fmt`; `HUA_TEST_TIMEOUT=<s>` limits each example (30, 0 = none); exit codes 0 ok, 1 failed/refused, 2 usage/unknown command/flag, 3 ambiguous/incomplete/untracked/unknown topic. -->
- Source tools: `hua outline <file> [--project]` (signatures with line numbers); `hua context <file> <rule> [--type] [--no-core] [--entry app.hua]`; `hua context <file> <CONST> [--key k]`; `hua context --project <entry>` (raw source under 4 KB, else outline).
- `hua impact <entry.hua> <symbol>` returns `NOT TRACKED` on record fields and ends with `// used by N rules: ...` (up to 8).
- `hua patch` rejects without `--entry` on a project cut at a walk cap (5000 files, 16 MB or 500 folders: `INCOMPLETE: ...`), as `rename` and `--delete` do; run from a narrower folder or module root. `--line "old" "new"` matches one trimmed line (0 or 2+ matches refuse). After writing, test files that `use` the patched file run and print `users: ...`.
- `hua fm --list` lists topics with sizes; `hua fm --topic fs,json` loads chunks (`--with-core` adds Core). `hua test <folder>` runs each `.hua` file's examples once (`--recursive` adds subfolders); `hua search <word> [folder]` caps at 20 matches and exits 1 on no match.
- Exit codes: 0 ok, 1 failed or refused (`search` no match), 2 usage, unknown command, or unknown flag, 3 ambiguous, incomplete (`diagnose` skipped files), untracked (field `impact`), or unknown topic (`fm --topic`). `hua run` exits with the program's code. See `hua help` (`hua fm --tools`) for the full command and flag list.
- `hua rename <file> Type.field new` updates the declaration, named arguments and `.field` reads typed as `Type`, refusing any site it cannot type.
- Checker & runtime diagnostics: `check`/`test` warn on unused locals (drop with `_ = f()`), pure values on their own line (`xs.sorted`), mutated container/record params in a `Nothing` rule, and `{name}` without `f"..."`. Faults name rule and line; nesting deeper than 400000 calls (or deep `==`, `<`, `Text(v)`, `json.emit`) faults R815, and out-of-memory or size-limit errors (range, text, or bytes above limit) fault R809. Mistyped commands, flags, rules or topics add `did you mean`.
- `hua version` is 3.0; plugin `hua` field must be `N.N[.N]` and `<= 3.0`. `hua pin` pins every module and fm file named by a plugin.
- Bundled C compiler: `hua toolchain` fetches `zig cc` (`tools/toolchain.pin`, `~/.cache/hua/toolchain` or `%LOCALAPPDATA%\hua\toolchain`); `hua` tries it first, then cc/gcc/clang (Windows: Visual Studio); `HUA_CC=<program>` overrides (`HUA_CC=msvc` forces Visual Studio).
- `net` and `signal` are reserved module names (`needs` may list them).
- Plugin data files (`plugin.json` `"data": ["data/table.bin"]`): compiled as `Bytes` constants (`<plugin>_data.TABLE_BIN`), pinned by hash (<= 2 MB/file, 4 MB/plugin). Native/data plugin source files must be tested via `use <plugin>` (e.g. `tests/all.hua`).
<!-- chunk: native -->
<!-- brief: - Native plugins: a plugin of `"kind": "native"` has a `native` block in `plugin.json` (`abi` 1 or 2, `sources`, `include`, `defines`, `system_libs`, `upstream`, `audit`) and writes `native rule name(a Int, p fs.Read, path Text) Int fails NativeError` (signature only) and `native handle Name` in one module; its C file defines `int32_t hp_<plugin>_<rule>(HpCall*, params..., out)` (see `compiler/runtime/hua_plugin.h`; `hp_fail`, `hp_text`, `hp_bytes`, `hp_absent`, `hp_push_*`, `hp_list_*`) and `hp_<plugin>_<Handle>_close(void*)`. Allowed parameter and result kinds: Int, Float, Bool, Text, Bytes, `[Int]`, `[Float]`, `[Text]`, `Buffer` (a parameter only: C gets the address and length of its bytes for the call, no copy), a handle, `fs.Files` / `fs.Read` followed by a Text path (the path is tested against the capability's folder before the plugin opens it, and a fake has no files), `keyring.Keyring` (C is handed nothing and runs only for the real `sys.secrets`; the same for `sound.Out`, `sound.Mic`, `sound.Midi`), result `Nothing`. `NativeError` is `{code Int, msg Text}`; `-1` no message, `-2` text not UTF-8 or holds NUL, `-3` a fake capability, `-4` outside the folder. Bytes are lent to C and copied out. A non-`fails` native rule that fails is fault R821; a handle of another type is R820. Only the plugin's own C code can make a handle. A shipped plugin is pinned in `CHECKED.json`; a native plugin you add yourself needs `hua trust <folder>` once (writes `trusted-local.json` in Hooah's own plugins folder (never in the project, so a downloaded project cannot trust itself)) and is stopped again when any of its files change. `tools/plugin_audit.sh <folder>` lists the symbols its C needs and refuses a call its `needs` do not allow. The plugin C is compiled once per compiler and flags into `build/plug/`. -->
<!-- brief: - Native plugins with threads (`"abi": 2`, `"threads": true`): a thread lives only as long as the handle that owns it and calls only `hp_queue_read`, `hp_queue_write`, `hp_source_post`; the program does `ev.watch(id)` and gets `event.Plugin(id, count)`; hold the handle with `defer`, it is closed after its last use. -->
<!-- brief: - A plugin takes an `action`, or a record that holds one (`stream.Stream`), only when its `needs` list `action`; a `native` rule never does. -->
- Native plugins with threads (`"abi": 2` and `"threads": true` in the `native` block): a C thread, or a callback on a system thread, may live between calls, but only as long as the handle that owns it, and may call only `hp_queue_read`, `hp_queue_write` and `hp_source_post`. A rule that gives a handle makes them with `hp_source_new(c)` and `hp_queue_new(c, bytes)` (a ring of bytes, one writer and one reader); another rule gives the program `hp_source_id(s)` for `ev.watch(id)`. `hp_<plugin>_<Handle>_close` stops and joins the thread. A handle is closed after its last use, so hold it: `defer audio.close(out)`. At the end of the program (also `sys.exit`, a fault, and a first stop request when `sys.signals` is not used) the open handles are closed, newest first; a close that takes over 2 seconds ends the program with a line on stderr. `hua trust` says that a plugin has threads.
- `action` in a plugin's `needs` (of either kind): it can be handed an `action`, or a record of them such as a `stream.Stream`. Which capability is inside is said by the call that hands it over, not by the manifest; `System`, `io.Out` and `dialogs.Picker` stay refused, a capability parameter still needs its own word, and a `native` rule never takes an action. Without the word take a `rule` value.
- A native plugin of `"abi": 2` whose `needs` list `ui` can ask for the program's main window with `hp_window(c, &w)`: the HWND on Windows, the X11 window and display on Linux, the NSView on macOS; 0 when no real window is open.
- Native plugins: a plugin of `"kind": "native"` has a `native` block in `plugin.json` (`abi` 1 or 2, `sources`, `include`, `defines`, `system_libs`, `upstream`, `audit`) and writes `native rule name(a Int, p fs.Read, path Text) Int fails NativeError` (signature only) and `native handle Name` in one module; its C file defines `int32_t hp_<plugin>_<rule>(HpCall*, params..., out)` (see `compiler/runtime/hua_plugin.h`; `hp_fail`, `hp_text`, `hp_bytes`, `hp_absent`, `hp_push_*`, `hp_list_*`) and `hp_<plugin>_<Handle>_close(void*)`. Allowed parameter and result kinds: Int, Float, Bool, Text, Bytes, `[Int]`, `[Float]`, `[Text]`, `Buffer` (a parameter only: C gets the address and length of its bytes for the call, no copy), a handle, `fs.Files` / `fs.Read` followed by a Text path (the path is tested against the capability's folder before the plugin opens it, and a fake has no files), `keyring.Keyring` (C is handed nothing and runs only for the real `sys.secrets`; the same for `sound.Out`, `sound.Mic`, `sound.Midi`), result `Nothing`. `NativeError` is `{code Int, msg Text}`; `-1` no message, `-2` text not UTF-8 or holds NUL, `-3` a fake capability, `-4` outside the folder. Bytes are lent to C and copied out. A non-`fails` native rule that fails is fault R821; a handle of another type is R820. Only the plugin's own C code can make a handle. A shipped plugin is pinned in `CHECKED.json`; a native plugin you add yourself needs `hua trust <folder>` once (writes `trusted-local.json` in Hooah's own plugins folder (never in the project, so a downloaded project cannot trust itself)) and is stopped again when any of its files change. `tools/plugin_audit.sh <folder>` lists the symbols its C needs and refuses a call its `needs` do not allow. The plugin C is compiled once per compiler and flags into `build/plug/`.
<!-- chunk: history -->
<!-- brief: - `sqlite` plugin (native, `use sqlite`; see `plugins/sqlite/FM-sqlite.md`): `sqlite.open(files, path)` / `sqlite.memory()` (the fake: a real in-memory database) -> `sqlite.Db fails sqlite.Error`; `exec(db, sql, [Value])` -> rows changed, `query(...)` -> `[{Text: Value}]`, `query_one`, `query_table`, `script`, `last_insert_id`, `begin` / `commit` / `rollback`, `close`; `Value` is `Null` / `Integer(n)` / `Real(x)` / `Str(s)` / `Blob(b)`; values only ever go in as bound parameters, one statement per `sql`, no ATTACH of a file, no extensions; `Error` is `Sql` / `Constraint(code, why)` / `Busy` / `ReadOnly` / `Corrupt` / `Io` / `Closed` / `Misuse` / `BadValue` / `BadText` / `Denied` / `NoFiles` / `Full` / `Other`. SQLite 3.55.0 is vendored (public domain); the first build compiles it (about 25 s, then cached). -->
- `sqlite` plugin (native, `use sqlite`; see `plugins/sqlite/FM-sqlite.md`): `sqlite.open(files, path)` / `sqlite.memory()` (the fake: a real in-memory database) -> `sqlite.Db fails sqlite.Error`; `exec(db, sql, [Value])` -> rows changed, `query(...)` -> `[{Text: Value}]`, `query_one`, `query_table`, `script`, `last_insert_id`, `begin` / `commit` / `rollback`, `close`; `Value` is `Null` / `Integer(n)` / `Real(x)` / `Str(s)` / `Blob(b)`; values only ever go in as bound parameters, one statement per `sql`, no ATTACH of a file, no extensions; `Error` is `Sql` / `Constraint(code, why)` / `Busy` / `ReadOnly` / `Corrupt` / `Io` / `Closed` / `Misuse` / `BadValue` / `BadText` / `Denied` / `NoFiles` / `Full` / `Other`. SQLite 3.55.0 is vendored (public domain); the first build compiles it (about 25 s, then cached).
- Example (S15 primitives): build bytes with one `join`, write them raw, set an exit code, give a child an environment name.
```
rule main(sys)
    joined = [Bytes("a"), Bytes("b")].join(Bytes(","))
    sys.out.write_bytes(joined)
    started = sys.clock.mono_ms()
    r = sys.proc.with_env({"LANG": "C"})
    res = r.run_args("echo", ["hi"], 0)
    when res
        Pass(x) => sys.print(x.stdout.trim)
        Fail(e) => sys.exit(2)
    end
    if sys.clock.mono_ms() - started > 60000
        sys.exit(3)
    end
end
```
- Core capabilities (`http`, `net`, `fs`, `proc`, `signal`, `hash`): `http` failures are a typed `http.Error` (see `http`), `.bytes` / `.stdout_bytes` and Bytes request bodies, `proc` `read_line` / `wait`, `fs` `info` / `copy`, `hash` raw digests and `hmac_sha256`, `sys.net` / `net.fake()` (TCP, UDP, typed `net.Error`), streaming `files.open` / `read_chunk` / `read_line` / `close`, `sys.signals` / `signal.fake()`, `runner.start_rw` / `write` / `close_input`.
`sys.net` / `net.fake()` (TCP, UDP, typed `net.Error`), streaming `files.open` / `read_chunk` / `read_line` / `close`, `sys.signals` / `signal.fake()`, `runner.start_rw` / `write` / `close_input`
- Checker fix (5b): a module's `Int fails Error` result may be handed on as the caller's `Int fails mod.Error` (it used to say "returns Int!Error, expected Int!mod.Error").
