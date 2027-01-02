# Hooah Surface Specification (Locked for C11 Compiler)

> **Authority:** [`docs/FM.md`](../docs/FM.md) and the compiler in `compiler/src/` are the authority for the language; this file is a quick-reference summary and is not audited separately.

Short rules for a model are in [FM.md](../docs/FM.md).
Every rule below is designed to eliminate Python/Rust near-misses, prevent cascading block errors, and compile cleanly to C11 -> native `.exe`.

## 1. Distinct Keywords & Declarations
- **Functions (rules):** `rule name(x Int, y Text) Text` (returns `Nothing` if return type omitted; `rule name(x Text) Int fails Text` for fallible functions).
- **Rules as values:** a rule's name without `(..)` is a value of its rule type: `rule(Int) Bool`, `rule(Text) Int fails Text`, `rule(Text)` (returns `Nothing`). The type stands where a type does (parameter, result, field, list item, map value; not a map key, set item or constant). `?` belongs to the result; an optional rule is `(rule() Text)?`. Types match exactly. `f(3)`, `b.on_press(3)` and `fs[0](3)` call one, and `.map`, `.keep`, `.any`, `.all`, `.sorted` and `.fold` take one. A rule value, or a record that holds one, has no `==`, order, key or JSON form. A name that holds a rule value may not also be the name of a rule of the file.
- **Inline rules:** `x => e`, `(a, b) => e`, `() => e`, `(x Int) => e`: a rule value written where it is used, with one expression as its body. A parameter without a type takes it from the place the rule goes to (list method, argument, field, item, result, an existing variable). The locals and parameters it reads are copied when it is made and are read-only inside. A parameter may not have the name of a variable in scope. In a `when`, a pattern followed by `=>` at the start of a line is an arm; an inline rule alone on such a line is written `(x) => e`.
- **Actions:** `action(Int) Text` is a rule type whose value may hold a capability. An inline rule that captures a capability, a value that holds one, or another action has an `action` type. A rule fits an action; an action never fits a rule, and no list method takes one. A type with an action in it is treated as a capability, and calling an action is a side effect for the order rule.
- **`each` over a rule value:** `each x from f` with `f` a `rule() T?` or `action() T?` calls `f()` before each turn and ends at `Absent`; `x` is a `T`. `f` is evaluated once. If the type says `fails E` the header is `each x from f?`, only in a rule that can hand on an `E`; a `Fail` leaves the rule like any `?`.
- **Cells:** `Cell(v)` makes a `Cell<T>`, a place that holds one value of the type `T` of `v`. `.get` gives a copy of it, `.set(v)` replaces it; both see the same place through every copy of the Cell (a variable, a parameter, a field, a captured name). `T` is plain data: no rule value, action, capability or Cell at any depth, so no Cell can reach itself and counting references frees every one. A native plugin handle is refused as well, and only named plain types are accepted. A Cell is treated as a capability (see "Values that hold a capability"), cannot be shown as a value or be a constant, and `Cell` is a reserved name. `.set` is a side effect for the order rule, `.get` is not; handing a Cell to a rule is one.
- **Buffers:** `Buffer(n)` (zero bytes) and `Buffer(b)` (a copy of the Bytes `b`) make a `Buffer`, a block of bytes of a fixed length that changes in place; every copy of the value is the same block. `buf[i]`, `buf[i] = x` (also `+=`, `-=`, `*=`), `.len`, `.is_empty`, `.fill(a, b, x)`, `.write(at, bytes)`, `buf[a..b]` and `.to_bytes` (copies, `Bytes`). `int8` and the `_le` / `_be` forms of `int16`, `uint16`, `int32`, `uint32`, `int64`, `float32`, `float64` read a number at a byte offset of a Buffer or of Bytes, and with `set_` write one in a Buffer. Out of range is R803, a value outside the kind R814, a stored infinity or NaN R806. A Buffer is treated as a capability, cannot be shown as a value, be a constant or go in a Cell, and `Buffer` is a reserved name. The writes are side effects for the order rule, the reads are not; handing a Buffer to a rule is one. A native rule may take one as a parameter: C gets its address and length for the call.
- **Generics:** a rule or a `data` record can take type parameters (`rule first<T>(xs [T]) T?`, `data Pair<A, B>`); a `choice` cannot. The arguments give the types, or they are written (`first([Int]())`, `Box<[Int]>([])`). A type parameter of a rule must appear in a parameter type.
- **Fold:** `xs.fold(start, rule)` gives a value of the type of `start`: the rule takes the value so far and the item.
- **Entry point:** `rule main(sys)` or `rule main(sys) fails Text`.
- **Records (`data`):**
  ```text
  data Item
      name Text
      qty Int
  end
  ```
- **Enums (`choice`):**
  ```text
  choice Status
      Ready
      Blocked(why Text)
  end
  ```
- **Named arguments** (`Item(qty: 2, name: "a")`) are only for `data` and variant constructors; `name:` in a rule or method call is an error (write the arguments in order).
- **Constants:** `LIMIT = 10` (top-level UPPER_CASE, literals/constants only).
- **Private items:** leading `_` (`rule _helper`, `data _Node`) stays file-private.

## 2. Explicit Non-Cascading Blocks (`end`)
Blocks do **not** rely on indentation to close; every compound header closes with `end` (`rule`, `data`, `choice`, `if`/`else if`/`else`, `while`, `each`, `when`).
- A syntax error on one line recovers to the next newline or matching `end` without cascading into subsequent items or blocks.
- Statements end at line breaks; lines continue only inside open `(`, `[`, or `{`. Comments start with `//`. A comment after a value whose whole text is code, with names the file uses (`n // k * 2`), is an error, since it drops the rest of an expression; `//` inside `{..}` of an f-string always is.

## 3. Types, Conversions, and Distinct Wrappers
- **Core types:** `Int` (64-bit signed), `Float` (64-bit IEEE), `Bool` (`true`, `false`), `Text`, `Nothing` (value `Nothing`), `Bytes`, `[T]` list, `{K: V}` map (`Text` or `Int` keys), `{T}` set.
- **Hex numbers:** `0x` and 1 to 16 hex digits, with `_` between digits (`0xff`, `0xFFFF_FFFF`), is an `Int` literal; the digits are its 64 bits (`0xffffffffffffffff == -1`). `0X`, `0b` and `0o` are errors.
- **Option (`T?`):** `Hold(x)` and `Absent`. A bare `T` is an error wherever a `T?` is expected (argument, field, variant value, assignment, list item, map value, result), and `Absent` is an error where a plain `T` is. A list or map that holds `Absent` holds optionals, also before its first `Hold(x)` says of what.
- **Result (`T fails E`):** `Pass(x)` and `Fail(e)` (or `fails E` alone for `Nothing fails E`). A variable, list, map or `Hold(..)` that has only `Pass(x)` in it so far remembers the type of `x`, and the first failure stored says what a failure holds (the same for `Fail(e)`); a message writes the side not known yet as `_` (`Text!_`), and an Option around a Result as `(T!E)?`. A bare value never fits where a Result is stored. `x.context(msg)` on a Result with a `Text` error puts `msg: ` in front of a failure's text.
- **Explicit conversions:** `Float(n)`, `Text(x)`, `Int(t)` -> `Int?`, `Float(t)` -> `Float?`, `Int(f)` (truncates toward zero).

## 4. Operators & Do-Not-Inherit Math Rules
- **Division:** `a / b` **always returns `Float`** (`7 / 2 == 3.5`). Whole-number division uses `a div b` (`7 div 2 == 3`, truncating toward zero). Division or remainder by zero faults (`R802`).
- **Power:** `n.pow(k)` on an Int takes an Int `k` and gives an Int; a negative `k` faults (`R814`), a result outside 64 bits faults (`R801`) like `*`, and a Float `k` is a check error. `x.pow(y)` on a Float gives a Float (faults as `math.pow`).
- **Remainder:** `a % b` keeps the dividend sign (`-7 % 2 == -1`).
- **Rounding:** `f.round(digits)` returns `Float` rounding decimal ties **away from zero** (`(2.625).round(2) == 2.63`, `(-2.625).round(2) == -2.63`). `f.fixed(digits)` formats with the same decimal tie-away-from-zero rule (`(58.25).fixed(1) == "58.3"`). `f.floor`, `f.ceil` return `Int`.
- **Text joining:** `+` joins `Text` (`"a" + "b"`) and `f"..."` interpolates (`f"n={x}"`); adjacent string literals (`"a" "b"`) are a checker error.
- **Logic & comparisons:** `== != < <= > >=`, `and or not`, `x in xs`, `x not in xs`.

## 5. Control Flow & Tests
- **Parameters are copies:** a list, map, set or record parameter changed in a rule does not change at the call. A change nobody can see is a check error: the parameter (for a record, the changed field) is not read after it, or a call that drops the result goes to a rule without capabilities that changes the variable it was given. An `each` item, a name a `when` arm binds and a local copied from a place (`first = xs[0]`, `it = m.get(k).or(d)`) follow the same rule: changed and then used is legal, changed and never read is an error that names the place to change.
- **Conditionals:** `if cond` / `else if cond` / `else` ... `end`.
- **Loops:** `while cond ... end`, `each x from xs ... end`, `each i from 0..n ... end`, `each x from f ... end`, `break`, `continue`. A range written with two literals that runs downward (`10..0`) is a check error; a range from variables that runs downward runs zero times.
- **Values that hold a capability:** a type with a capability in it at any depth is treated as a capability: no `==`, order, membership, sort key, map key or JSON, and no per-item rule takes it (`.map`, `.keep`, `.any`, `.all`, `.sorted(rule)`, `.fold`). Its plain fields can be used for all of these.
- **Cleanup:** `defer <call>` runs the call (a rule, or a method of a capability) when its enclosing block ends, on every way out except a fault and `sys.exit`; last `defer` first; receiver and arguments are evaluated on the `defer` line; its result and failure are dropped. `check` warns when the call can fail; `defer _ = <call>` drops the failure on purpose, runs the same, and is an error when the call cannot fail. A `defer` that is the last statement of its block is an error (it would run at once). `defer` is a word only at the start of a statement with a name after it.
- **Unicode in `.trim`:** `.trim` also removes Unicode spaces (no-break space, ideographic space and the like), not only ASCII ones.
- **Fused `map` / `keep` / `fold`:** a chain may run as one loop, so when more than one item would fault, the fault reported can be a different one from running each step over the whole list first.
- **Pattern matching (`when`):**
  ```text
  when res
      Pass(v) => sys.print(v)
      Fail(e) => sys.warn(e)
  end
  ```
  A place inside a pattern holds a name, `_` or a pattern again (`Pass(Hold(Item(name, 0)))`, no range); the tests run left to right, outside in. A `when` over a Result, an Option, a Bool or a choice must match every value: the error names one that is missed. An arm that can never run is an error.
- **Inline examples (`>>`):** `>> expr` (boolean assertion, e.g. `>> add(2, 3) == 5` or `>> (2, 3) == 5` directly above `rule`).
- **CLI:** `hua check <file>`, `hua test <file>`, `hua build <file> [-OutExe out.exe]`, `hua run <file>` (`-o out` and `-OutExe out` are the same on every launcher; an unknown flag or a second file is a usage error, exit 2; `hua run <file> [-v]` gives every later word to the program). The compiler binary itself is `hua <build|test> <in.hua> <out.c>`.
- **Child programs:** `run_args` gives `.stdout` / `.stdout_bytes` and `.stderr` apart, and `Fail` with the reason when the program cannot be started (never an exit code of 127 made by the runtime). What `run_args`, `start` and `start_rw` started ends with your program, also when that is killed; `start_detached` gives a token that `adopt` takes up again, also from another program.

- **Order inside one expression:** the parts of a call, an operator, a list, map or set, an f-string, an index, a slice and a range run left to right, so the leftmost fault or `?` wins. In `place[i] = x` and `place[i].add(x)` (also `.pop`, `.remove_at`, `.remove`) the index expressions run first, then the value, then the place is looked up. Two parts that change or read the same thing stay an error ("bind the call to a variable first").
- **Recursion:** every build path (`hua.ps1`, `hua.sh`, `bootstrap`, `rebuild`) gives the program a 256 MiB stack (on Linux the runtime raises its own soft limit; a lower hard limit gives less). Past 400,000 nested rule calls, or when the stack is full, it stops with fault R815. A rule of more than 24 expressions counts for one call per 8 of them (128 at most), so large rules stop earlier, at the same call with every C compiler; one of more than about 1,000 expressions may fill the stack first in an unoptimized build (`hua test`). A rule whose last act is to call itself (`return f(..)` or the last line, whatever the types of its parameters and result) is a loop and does not nest; more than 100,000,000 such turns in a row is also R815. `main`, a call under a pending `defer` and a call with `?` after it are ordinary calls.
- **Checked run mode (a testing tool, off by default):** with `HUA_VERIFY=1` set, `build`, `run` and `test` write C that tests every value against its declared type (written or inferred) where it enters a parameter, field, list, map, set, variable or result; a wrong one stops with fault R816, which names the source line, the type expected and the value found. A value where the checker has no full type is listed as `unverified` on stderr. `HUA_VERIFY_REPORT=FILE` lists every site in FILE and does not stop. Details: `compiler/runtime/hua_verify.h`.

## 6. Modules and folders
- **`use` line:** `use name`, `use folder.name` or `use folder.name as local`, at the top of the file, one module per line. Parts are identifiers joined by dots; no file paths, quotes, `..` or extension. Anything else on the line is an error (it used to be dropped silently).
- **Module root:** the nearest folder at or above the entry file that holds `hua.toml` (version 1: empty or `#` comments only; a setting is an error); without one, the entry's own folder. `use fishing.plan` is `<root>/fishing/plan.hua` from every file of the program, and project plugins and `plugins/TRUSTED.json` are read from `<root>/plugins/`.
- **Names:** a module is called by its last part (`plan.rule()`) or its `as` name. One name per file for the whole program: two files under one name, or one file under two names, is an error. A dotted or aliased module may not take a standard module's name, a plugin's name or `entry`; `use net` with a net.hua in the module root is an error too (the standard module `net` is the one meant, and that file could never be reached); a plugin's own files use plain names.
- **Variants of two modules:** two modules a file uses may each have a variant of the same name. It is then written with its module, in a call and in a `when` (`toml.OutOfRange`); the bare name, and the name of another module's choice where one is expected, are errors that say what to write.
- **What a plugin may be handed:** each capability in a parameter of a plugin's rules (also inside a list or a record) has a word in `needs` of `plugin.json`. The word `action` allows a parameter that is or holds an `action`, which may hold any capability; it opens the way to nothing else, and a `native` rule never takes one. A word no rule uses is an error, except `random`, which is for a native plugin whose C code asks the system for random bytes. `hua trust` names `audio`, `mic`, `midi` and `action`.
- **No silent choice:** a bare `use pf` written in a file below the root, with another `pf.hua` beside that file, is an error naming both files; so is a `plugins/` folder or `TRUSTED.json` between the entry and the root. Letter case must match the real file and folder names on every system; Windows device names (`con`, `nul`, `com1`, ...) are refused.
- **Folder tests:** `hua test <folder>` tests the folder's files with `>>` examples; `--recursive` adds subfolders. A used module that is itself in that list runs its examples once, in its own run.
