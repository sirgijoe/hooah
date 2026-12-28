# FM-nativedemo

`use nativedemo` is the smallest native plugin: a few C functions behind a typed Hooah API. It exists to test the native route, not for real programs.

- `nativedemo.add(a, b)` -> `Int fails nativedemo.Error` (`Code(1, "overflow")` when the sum does not fit); `scale(x, k)` -> `Float`; `is_even(n)` -> `Bool`.
- `upper(s)` -> `Text fails Error` (ASCII upper case); `first_word(s)` -> `Text?`; `shout_all(xs [Text])` -> `[Text]`.
- `sum_bytes(b Bytes)` -> `Int`; `make_bytes(n)` -> `Bytes fails Error`; `sum_list(xs [Int])` -> `Int`; `range_list(n)` -> `[Int]`; `mean(xs [Float])` -> `Float fails Error`.
- `fill_ramp(buf Buffer, start)` -> `Int` (how many bytes it wrote): C writes `start`, `start + 1`, ... into the Buffer of the caller, with no copy. `same_block(a, b)` -> `Bool`: did C get one address for both?
- A handle: `c = nativedemo.new_counter(5)?` -> `nativedemo.Counter fails Error`; `nativedemo.bump(c, n)` -> `Int`; `nativedemo.live()` -> counters alive in C. The C memory is freed when the last copy of `c` is gone.
- `file_size(rd fs.Read, name)` -> `Int fails Error`, `can_write(files fs.Read, name)` -> `Bool fails Error`: C gets one path that has been checked against the folder of `rd`; outside it, or on a fake file system, the call is a `Fail` and C never runs. `calls()` counts the calls that reached C. `size_by_name(rd, name)` opens by name: in a limited folder it is refused on Linux and macOS.
- `Error` is `Code(code, why)`: the number and message the C code gave (`-1` no message, `-2` bad text result, `-3` needs real files, `-4` path outside the folder).
