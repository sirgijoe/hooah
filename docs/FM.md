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
- **Types, Math & Text:**
  - Core types: `Int` (64-bit), `Float` (IEEE 64-bit), `Bool` (`true`/`false`), `Text`, `Nothing`, `[T]`, `{K: V}`, `T?`, `T fails E`.
  - Division: `/` ALWAYS returns `Float` (`7 / 2 == 3.5`); use `div` for integer division (`7 div 2 == 3`). `%` keeps dividend sign (`-7 % 2 == -1`); for non-negative Euclidean mod use `((n % b) + b) % b`.
  - Decimal tie-away-from-zero rounding: `x.round(digits)` -> `Float`, `x.fixed(digits)` -> `Text`; `x.floor` / `x.ceil` -> `Int`; `x.abs`, `x.sqrt`.
  - Text: `+` or `f"...{expr}..."`; conversions `Text(v)`, `Float(n)`, `Int(s)` -> `Int?`, `Float(s)` -> `Float?`.
  - Loops & conditionals: `if ... else if ... else ... end`, `while cond ... end`, `each x from xs ... end`, `each i from 0..n ... end`.
  - Inline tests: `>> expr` or `>> (args) == expected` immediately above `rule` (only `== expected` is valid in short `>> (args)` form; to check `.is_fail` or fields, name the rule: `>> f(args).is_fail`). Running `hua test entry.hua` runs tests in the entry file and every `use`d module.

## FM Data & Choice
- Construct records positionally: `Item("mug", 2)` (optional fields `[T]?`, `{K: V}?` work normally). Copy-on-write value semantics isolate mutations on copied `data`/`[T]`/`{K: V}` values — helpers that transform a collection must return it and callers must reassign (`xs = add_one(xs)`). Capability handles (`io.Out`, `fs.Files`, `rand.Source`, `http.Client`, `proc.Runner`) are the exception and mutate shared state.
- Multi-file modules: place `use helper` at the top of the file; reference imported items as `helper.Item`, `helper.rule_name(...)`, `helper.CONST`. Leading `_` keeps items file-private.
- Pattern match with `when x ... end` (single-line `Pat => expr` or multi-line indented statements; zero ambiguity):
  - Variants: `Info => ...`, `Blocked(why) => ...`, `Fatal(c, d) => ...`, literals `"a" => ...`, `1 => ...`, catch-all `_ => ...`.

## FM Errors & Options
- Option `T?`: wrap with `Hold(x)` or `Absent`. Unwrap with `.or(default)` or `.ok_or(err)` (turns `T?` into `T fails E`).
- Result `T fails E`: wrap with `Pass(x)` or `Fail(e)`. Propagate early with `?` (`v = fallible()?` or `fallible().or_err("msg")?`).
- Predicates: `.is_pass`, `.is_fail`, `.is_hold`, `.is_absent`.

## FM Containers & Sorting
- Lists `[T]`: `.len`, `.is_empty`, `.add(x)` (mutates in place), `.pop()`, `.remove_at(i)` -> `T`, `.get(i)` -> `T?`, `.first` / `.last` / `.min` / `.max` -> `T?`, `.sum`, `.unique`, `.reversed`, `.concat(other)`, `.count(x)`, `.index_of(x)` -> `Int?`, `xs[a..b]`, `x in xs`.
- Sorting: `xs.sorted`, `xs.sorted(desc)`, `xs.sorted(.field)`, `xs.sorted(.field, desc)`, `xs.sorted(key_rule)`.
- Maps `{K: V}`: `{}` or `{K: V}()`, `m[k] = v`, `m[k] += delta`, `m.get(k)` -> `V?`, `m.remove(k)` -> `V?`, `k in m`, `m.keys`, `m.values`.
- Text helpers: `.trim`, `.trim(chars)`, `.lower`, `.upper` (simple 1-to-1 locale-independent Unicode case mapping for Latin, Greek, and Cyrillic: e.g. `É` <-> `é`, while length-changing/locale-specific forms like `ß` stay `ß`), `.words`, `.words(seps)`, `.lines`, `.chars`, `.split(sep)`, `.replace(a, b)`, `.after(p)`, `.starts_with(p)`, `.ends_with(p)`, `.contains(p)`, `.index_of(p)`, `.pad_start(w, fill)`, `.is_digits`, `.is_letters`, `xs.join(sep)`.

## FM Capabilities & Stdlib
- `io`: `sys.out` (`io.Out`: `.print(v)`, `.warn(v)` — prints `Text(v)` as one item), `io.fake_out()` (`.printed` -> `[Text]`), `sys.read_line()` -> `Text?`, `sys.env(name)` -> `Text?` (`Hold(v)` or `Absent`). (`sys.print([Text])` prints one line per element; `out.print([Text])` formats the list.)
- `fs`: `sys.files` (`fs.Files` / `fs.Read`): `.read(p)` -> `Text fails fs.Error`, `.write(p, txt)` -> `Nothing fails fs.Error`, `.append(p, txt)` -> `Nothing fails fs.Error`, `.exists(p)` -> `Bool`, `.list(dir)` -> `[Text] fails fs.Error`, `.make_dir(dir)` -> `Nothing fails fs.Error`, `.move(src, dst)` -> `Nothing fails fs.Error`, `.remove(p)` -> `Nothing fails fs.Error`, `.read_only(dir)` -> `fs.Read`; fakes `fs.fake_read({...})`, `fs.fake({...})`; errors `fs.NotFound(p)`, `fs.Denied(p)`, `fs.BadPath(p)`, `fs.Failed(p, reason)`.
- `path`: `path.join(a, b)`, `path.name(p)`, `path.stem(p)`, `path.ext(p)`, `path.parent(p)` -> `Text`.
- `time`: `sys.clock` / `time.fake_clock(ms)`, `clock.now_ms` -> `Int`, `time.from_ms(ms)`, `time.iso(dt)` -> `Text`.
- `rand`: `sys.random` / `rand.fake(seed)`, `rng.int(lo, hi)` -> `Int`, `rng.float()` -> `Float`, `rng.pick(xs)` -> `T?`, `rng.shuffled(xs)` -> `[T]`.
- `json`: `json.emit(v)`, `json.emit_pretty(v)` -> `Text`, `json.parse(txt)` / `json.parse<T>(txt)` -> `T fails json.Error`.
- `csv`: `csv.parse(txt)` -> `[[Text]]`, `csv.recs<T>(txt)` -> `[T]`, `csv.emit(rows)` -> `Text`.
- `regex`: `regex.matches(pat, txt)` -> `Bool`, `regex.find(pat, txt)` -> `Text?`, `regex.find_all(pat, txt)` -> `[Text]`, `regex.replace(pat, txt, repl)` -> `Text`, `regex.split(pat, txt)` -> `[Text]`.
- `http`: `sys.http` (`http.Client`) or `http.fake({url: body})`, `client.get(url)` -> `http.Response fails Text`, `client.post(url, body, content_type)` -> `http.Response fails Text`, `client.request(method, url, body, headers)` -> `http.Response fails Text` (`http.Response` has `.status Int`, `.body Text`, `.ok Bool`).
- `proc`: `sys.proc` (`proc.Runner`) or `proc.fake({cmd: stdout})`, `runner.run(cmd)` -> `proc.Result fails Text` (`proc.Result` has `.code Int`, `.stdout Text`, `.ok Bool`).
- `ai`: `ai.fake(replies)`, `sys.model`, `model.ask<Choice>(prompt)`, `ai.Unavailable(reason)`, `ai.BadReply(reason, reply)`.
