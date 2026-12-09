# Hooah Surface Specification (Locked for C11 Compiler)

Built from [HOOAH-PRINCIPLES.md](../docs/HOOAH-PRINCIPLES.md) and [LOOKALIKE-TABLE.md](../docs/LOOKALIKE-TABLE.md).
Every rule below is designed to eliminate Python/Rust near-misses, prevent cascading block errors, and compile cleanly to C11 -> native `.exe`.

## 1. Distinct Keywords & Declarations
- **Functions (rules):** `rule name(x Int, y Text) Text` (returns `Nothing` if return type omitted; `rule name(x Text) Int fails Text` for fallible functions).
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
- **Constants:** `LIMIT = 10` (top-level UPPER_CASE, literals/constants only).
- **Private items:** leading `_` (`rule _helper`, `data _Node`) stays file-private.

## 2. Explicit Non-Cascading Blocks (`end`)
Blocks do **not** rely on indentation to close; every compound header closes with `end` (`rule`, `data`, `choice`, `if`/`else if`/`else`, `while`, `each`, `when`).
- A syntax error on one line recovers to the next newline or matching `end` without cascading into subsequent items or blocks.
- Statements end at line breaks; lines continue only inside open `(`, `[`, or `{`. Comments start with `//`.

## 3. Types, Conversions, and Distinct Wrappers
- **Core types:** `Int` (64-bit signed), `Float` (64-bit IEEE), `Bool` (`true`, `false`), `Text`, `Nothing` (value `Nothing`), `[T]` list, `{K: V}` map (`Text` or `Int` keys).
- **Option (`T?`):** `Hold(x)` and `Absent`.
- **Result (`T fails E`):** `Pass(x)` and `Fail(e)` (or `fails E` alone for `Nothing fails E`).
- **Explicit conversions:** `Float(n)`, `Text(x)`, `Int(t)` -> `Int?`, `Float(t)` -> `Float?`, `Int(f)` (truncates toward zero).

## 4. Operators & Do-Not-Inherit Math Rules
- **Division:** `a / b` **always returns `Float`** (`7 / 2 == 3.5`). Whole-number division uses `a div b` (`7 div 2 == 3`, truncating toward zero). Division or remainder by zero faults (`R802`).
- **Remainder:** `a % b` keeps the dividend sign (`-7 % 2 == -1`).
- **Rounding:** `f.round(digits)` returns `Float` rounding decimal ties **away from zero** (`(2.625).round(2) == 2.63`, `(-2.625).round(2) == -2.63`). `f.fixed(digits)` formats with the same decimal tie-away-from-zero rule (`(58.25).fixed(1) == "58.3"`). `f.floor`, `f.ceil` return `Int`.
- **Text joining:** `+` joins `Text` (`"a" + "b"`) and `f"..."` interpolates (`f"n={x}"`); adjacent string literals (`"a" "b"`) are a checker error.
- **Logic & comparisons:** `== != < <= > >=`, `and or not`, `x in xs`, `x not in xs`.

## 5. Control Flow & Tests
- **Conditionals:** `if cond` / `else if cond` / `else` ... `end`.
- **Loops:** `while cond ... end`, `each x from xs ... end`, `each i from 0..n ... end`, `break`, `continue`.
- **Pattern matching (`when`):**
  ```text
  when res
      Pass(v) => sys.print(v)
      Fail(e) => sys.warn(e)
  end
  ```
- **Inline examples (`>>`):** `>> expr` (boolean assertion, e.g. `>> add(2, 3) == 5` or `>> (2, 3) == 5` directly above `rule`).
- **CLI:** `hua check <file>`, `hua test <file>`, `hua build <file> [-OutExe out.exe]`, `hua run <file>` (the launchers `hua.cmd`/`hua.ps1`; `hua.sh` on Linux and macOS takes `-o out` instead). The compiler binary itself is `hua <build|test> <in.hua> <out.c>`.
