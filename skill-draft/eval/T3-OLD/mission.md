# Mission: five small planned Hooah rules with >> tests

## FM
(Hooah Field Manual, docs\FM.md, included verbatim. Use ONLY this syntax.)

# Hooah Field Manual (Compiler-Verified)

## FM Core (Always Loaded)
- **Declarations & Explicit `end` Blocks:**
  - `rule name(x Int, y Text) Text ... end` (omit return type for `Nothing`; add `fails E` for fallible rules: `rule f(s Text) Int fails Text`).
  - `rule main(sys)` or `rule main(sys) fails Text` is the entry point (`sys.args`, `sys.print`, `sys.warn`).
  - `data Item` ... `end` for product records; `choice Status` ... `end` for tagged enums; top-level `UPPER_CASE = literal` constants; leading `_` marks file-private items.
  - Every `rule`, `data`, `choice`, `if`/`else if`/`else`, `while`, `each`, and `when` closes with explicit `end`. Statements end at newlines; lines continue inside `(...)`, `[...]`, `{...}`.
- **Syntax Traps:**
  - Comments start with `//` only; `#` and `--` are errors.
  - `if` is a statement, never a value: assign inside each branch (`if c` / `y = 1` / `else` / `y = 2` / `end`).
  - Inside `f"...{expr}..."` do not write quotes or `\"`; bind the value to a variable first, then interpolate it.
  - Calls with side effects inside one expression run in no defined order (`f"{xs.pop()}{xs.pop()}"` can swap); bind each call to a variable on its own line first.
  - `//` always starts a comment: `n // 2` is not integer division and silently becomes `n`; write `n div 2`.
  - A variable keeps one type (an `Int` assigned to a `Float` variable or stored in a `Float` slot is converted to `Float`: `3` becomes `3.0`), and a loop variable or `when` name must not reuse a name already in scope (`each name from xs` when `name` exists is an error).
  - A rule that returns a value must end in a value on every path: an `if` without `else`, a loop, or a literal `when` with no `_` arm as the last statement is an error. When the last statement is a `when`, it must cover every variant (or `Hold` and `Absent`, `Pass` and `Fail`, `true` and `false`) or end in `_`.
  - `.add`, `.pop` and `.remove_at` change a list in place, so call them on a variable (`xs.pop()`), not on a call result (`mk().pop()`).
- **Types, Math & Text:**
  - Core types: `Int` (64-bit), `Float` (IEEE 64-bit), `Bool` (`true`/`false`), `Text`, `Nothing`, `[T]`, `{K: V}`, `T?`, `T fails E`.
  - Division: `/` ALWAYS returns `Float` (`7 / 2 == 3.5`); use `div` for integer division (`7 div 2 == 3`). `%` keeps dividend sign (`-7 % 2 == -1`); for non-negative Euclidean mod use `((n % b) + b) % b`.
  - Decimal tie-away-from-zero rounding: `x.round(digits)` -> `Float`, `x.fixed(digits)` -> `Text`; `x.floor` / `x.ceil` -> `Int`; `x.abs`, `x.sqrt`.
  - Literals: no exponent numbers (`1e3` is an error; write `1000.0`); names are ASCII only; in strings the only escapes are `\n \r \t \$ \" \\` (`\$` is a literal `$`), any other `\x` is an error. A list or map literal holds one type (`[1, "a"]` is an error; use a `data` record), except a literal passed directly to `json.emit`.
  - Text: `+` or `f"...{expr}..."`; conversions `Text(v)`, `Float(n)`, `Int(s)` -> `Int?`, `Float(s)` -> `Float?` (strict: leading spaces, hex, `inf` and `nan` give `Absent`). Float division by zero is a fault (R802). `Text(v)`, f-strings and `out.print` show a payload variant by position (`Gray(4)`); `json.emit` writes `{"Gray":{"level":4}}`.
  - Built-in methods are checked for argument count and types (`"abc".trim(1, 2)` is an error). Properties take no parentheses (`s.trim`, `s.words`, not `s.trim()`), and `.remove(key)` is for maps (use `.remove_at(i)` on lists). A mixed Int and Float list or map literal is one `Float` collection (`[1, 2.5]` is `[1.0, 2.5]`).
  - Loops & conditionals: `if ... else if ... else ... end`, `while cond ... end`, `each x from xs ... end`, `each i from 0..n ... end`.
  - Control flow: `return x` leaves a rule early; `break` and `continue` work inside `while` and `each`; `not x` negates a Bool (also `and`, `or`).
  - Inline tests: `>> expr` or `>> (args) == expected` immediately above `rule` (only `== expected` is valid in short `>> (args)` form; to check `.is_fail` or fields, name the rule: `>> f(args).is_fail`). Running `hua test entry.hua` runs tests in the entry file and every `use`d module.

## FM Data & Choice
- Construct records positionally: `Item("mug", 2)` (optional fields `[T]?`, `{K: V}?` work normally). Copy-on-write value semantics isolate mutations on copied `data`/`[T]`/`{K: V}` values — helpers that transform a collection must return it and callers must reassign (`xs = add_one(xs)`). Capability handles (`io.Out`, `fs.Files`, `rand.Source`, `http.Client`, `proc.Runner`) are the exception and mutate shared state.
- Multi-file modules: place `use helper` at the top of the file; reference imported items as `helper.Item`, `helper.rule_name(...)`, `helper.CONST`. Leading `_` keeps items file-private.
- Pattern match with `when x ... end` (single-line `Pat => expr` or multi-line indented statements; zero ambiguity):
  - Variants: `Info => ...`, `Blocked(why) => ...`, `Fatal(c, d) => ...`, literals `"a" => ...`, `1 => ...`, catch-all `_ => ...`.

## FM Errors & Options
- Option `T?`: wrap with `Hold(x)` or `Absent`. Unwrap with `.or(default)` or `.ok_or(err)` (turns `T?` into `T fails E`).
- Result `T fails E`: wrap with `Pass(x)` or `Fail(e)`. Propagate early with `?` (`v = fallible()?` or `fallible().or_err("msg")?`); `?` is only valid in a rule that `fails` or returns an Option, and `?` on an Option inside a `fails E` rule needs `.ok_or(e)?`.
- Predicates: `.is_pass`, `.is_fail`, `.is_hold`, `.is_absent`.

## FM Containers & Sorting
- Lists `[T]`: `.len`, `.is_empty`, `.add(x)` (mutates in place), `.pop()`, `.remove_at(i)` -> `T`, `.get(i)` -> `T?`, `.first` / `.last` / `.min` / `.max` -> `T?`, `.sum`, `.unique`, `.reversed`, `.concat(other)`, `.count(x)`, `.index_of(x)` -> `Int?`, `xs[a..b]`, `x in xs`.
- Sorting: `xs.sorted`, `xs.sorted(desc)`, `xs.sorted(.field)`, `xs.sorted(.field, desc)`, `xs.sorted(key_rule)`.
- Maps `{K: V}`: `{}` or `{K: V}()`, `m[k] = v`, `m[k] += delta`, `m.get(k)` -> `V?`, `m.remove(k)` -> `V?`, `k in m`, `m.keys`, `m.values`.
- Text helpers: `.trim`, `.trim(chars)`, `.lower`, `.upper` (simple 1-to-1 locale-independent Unicode case mapping for Latin, Greek, and Cyrillic: e.g. `É` <-> `é`, while length-changing/locale-specific forms like `ß` stay `ß`), `.words`, `.words(seps)`, `.lines`, `.chars`, `.split(sep)`, `.replace(a, b)`, `.after(p)`, `.starts_with(p)`, `.ends_with(p)`, `.contains(p)`, `.index_of(p)`, `.pad_start(w, fill)`, `.is_digits`, `.is_letters`, `xs.join(sep)`.

## FM Capabilities & Stdlib
- `io`: `sys.out` (`io.Out`: `.print(v)`, `.warn(v)` — prints `Text(v)` as one item), `io.fake_out()` (`.printed` -> `[Text]`), `sys.read_line()` -> `Text?`, `sys.env(name)` -> `Text?` (`Hold(v)` or `Absent`). (`sys.print([Text])` prints one line per element; `out.print([Text])` formats the list.)
- `fs`: `sys.files` (`fs.Files` / `fs.Read`): `.read(p)` -> `Text fails fs.Error`, `.write(p, txt)` -> `Nothing fails fs.Error`, `.append(p, txt)` -> `Nothing fails fs.Error`, `.exists(p)` -> `Bool` (false for a folder), `.list(dir)` -> `[Text] fails fs.Error`, `.make_dir(dir)` -> `Nothing fails fs.Error`, `.move(src, dst)` -> `Nothing fails fs.Error`, `.remove(p)` -> `Nothing fails fs.Error`, `.read_only(dir)` -> `fs.Read`; fakes `fs.fake_read({...})`, `fs.fake({...})`; errors `fs.NotFound(p)`, `fs.Denied(p)`, `fs.BadPath(p)`, `fs.Failed(p, reason)`.
- `path`: `path.join(a, b)`, `path.name(p)`, `path.stem(p)`, `path.ext(p)`, `path.parent(p)` -> `Text`.
- `time`: `sys.clock` / `time.fake_clock(ms)`, `clock.now_ms` -> `Int`, `time.from_ms(ms)`, `time.iso(dt)` -> `Text`.
- `rand`: `sys.random` / `rand.fake(seed)`, `rng.int(lo, hi)` -> `Int`, `rng.float()` -> `Float`, `rng.pick(xs)` -> `T?`, `rng.shuffled(xs)` -> `[T]`; if the operating system random source is missing it faults (R811).
- `json`: `json.emit(v)`, `json.emit_pretty(v)` -> `Text`, `json.parse(txt)` / `json.parse<T>(txt)` -> `T fails json.Error` (with `<T>` the shape of `T` is checked: a missing field or a wrong type is a `json.Error` naming the field path, extra fields are allowed, an `Int` field rejects `3.0`, a `Float` field accepts `3`; without `<T>` you get raw values).
- `csv`: `csv.parse(txt)` -> `[[Text]] fails csv.Error` (header row included; use `?`), `csv.emit(rows)` -> `Text`. `csv.recs<T>(txt)` -> `[T] fails csv.Error` builds records by matching header names to fields (any order, extra columns ignored, cells converted to the field type; a bad cell is an error naming row and column).
- `regex`: `regex.matches(pat, txt)` -> `Bool`, `regex.find(pat, txt)` -> `Text?`, `regex.find_all(pat, txt)` -> `[Text]`, `regex.replace(pat, txt, repl)` -> `Text`, `regex.split(pat, txt)` -> `[Text]`; a bad pattern is a fault (R812 "bad regex pattern").
- `http`: `sys.http` (`http.Client`) or `http.fake({url: body})`, `client.get(url)` -> `http.Response fails Text`, `client.post(url, body, content_type)` -> `http.Response fails Text`, `client.request(method, url, body, headers)` -> `http.Response fails Text` (`http.Response` has `.status Int`, `.body Text`, `.ok Bool`).
- `proc`: `sys.proc` (`proc.Runner`) or `proc.fake({cmd: stdout})`, `runner.run(cmd)` -> `proc.Result fails Text` (`proc.Result` has `.code Int`, `.stdout Text`, `.ok Bool`).
- `ai`: `ai.fake(replies)`, `sys.model`, `model.ask<T>(prompt)` (T a choice, Text, Int, Float, Bool, list, map or record; the reply is checked against T like `json.parse<T>`, and a wrong shape is `ai.BadReply`), `ai.Unavailable(reason)`, `ai.BadReply(reason, reply)`.

## BAR
Goal: write one file, rules.hua, containing 5 small rules, each with a `>>` inline test directly above it.
Plan (already decided, just execute):
1. add(a Int, b Int) Int : returns a + b. Tests: >> (2, 3) == 5 ; >> (-1, 1) == 0
2. clamp(x Int, lo Int, hi Int) Int : lo if x < lo, hi if x > hi, else x. Tests: >> (5, 0, 10) == 5 ; >> (-3, 0, 10) == 0 ; >> (42, 0, 10) == 10
3. is_even(n Int) Bool : true when n is even; use ((n % 2) + 2) % 2 == 0 (negatives must work). Tests: >> (4) == true ; >> (7) == false ; >> (-2) == true
4. title_case(s Text) Text : upper-case the first letter of each word, lower-case the rest, words joined by one space (use .words, .chars/.upper/.lower, join; bind values to variables first, no quotes inside f-strings). Tests: >> ("hello world") == "Hello World" ; >> ("hELLO") == "Hello"
5. sum_list(xs [Int]) Int : sum of the list, 0 for empty (use an each loop or .sum). Tests: >> ([1, 2, 3]) == 6 ; >> ([]) == 0
Constraints: `//` comments only, explicit `end` on every block, no constant products, no `n // 2`, `>>` tests immediately above each `rule`.

## WORK
Write rules.hua with the five rules and tests above. Run `hua test rules.hua`. If a test fails, fix the rule (not the test) and rerun; stop and report after two failed attempts.

## AAR
Report: the final rules.hua, the `hua test` result (pass/fail per rule), and any syntax surprises or compiler problems met. Propose, do not edit, any KNOWN-BUGS entry.

## FINISHED PRODUCT
rules.hua with 5 rules (add, clamp, is_even, title_case, sum_list), every `>>` test passing under `hua test rules.hua`.
