# FM-bignum

`use bignum` gives arbitrary-size integers (`Big`) and exact decimals (`Dec`) in pure Hooah. No capability, file or network access. There are no operators: write `bignum.add(a, b)`, `bignum.parse(text)`, `bignum.to_text(b)`. `inf` and `nan` do not exist here by design. Int overflow is a fault in Hooah; Big never overflows (limits at the end).

- `bignum.Big(sign, mag)`: `sign` is -1, 0 or 1; `mag` is the magnitude as `[Int]` limbs in base 1000000000, least significant first, no high zero limbs; zero is `Big(0, [])`. Never build one by hand: use `parse`, `from_int`, `from_hex`, `zero()`. Fields are readable but treat them as private.
- `bignum.Pair(q, r)`: result of `divmod`. `bignum.Round`: `HalfEven`, `HalfUp`, `Down`.

## Big
- `parse(text)` -> `Big fails Text`: optional `+` or `-`, then one or more digits `0-9`. Leading zeros are fine. Anything else fails (empty, `-`, spaces, underscores, `.`, `e5`, `0x`, non-ASCII digits). `-0` is zero.
- `to_text(b)` -> `Text` (decimal, `-` for negatives, no padding; zero is `"0"`). `from_int(n)` -> `Big` (any Int, including the smallest). `zero()` -> `Big`.
- `to_int(b)` -> `Int fails Text`: fails when the value is outside -9223372036854775808..9223372036854775807.
- `add(a, b)`, `sub(a, b)`, `mul(a, b)` -> `Big` (schoolbook multiply; no Karatsuba). `neg(b)`, `abs(b)`.
- `divmod(a, b)` -> `Pair fails Text`: TRUNCATING division. `q` is cut toward zero, `r` has the sign of `a` (or is 0), `a == q*b + r`, `|r| < |b|`. `-7` by `2` gives `q=-3, r=-1`. Division by zero fails with `bignum.divmod: division by zero`.
- `divmod_floor(a, b)` -> `Pair fails Text`: FLOOR division. `q` is rounded toward negative infinity, `r` is 0 or has the sign of `b`, `a == q*b + r`. `-7` by `2` gives `q=-4, r=1`; `7` by `-2` gives `q=-4, r=-1`. Same zero failure.
- `pow(b, n Int)` -> `Big fails Text`: fails only for negative `n`. `pow(x, 0)` is 1 for every x (including 0).
- `cmp(a, b)` -> -1, 0, 1. `sign(b)` -> -1, 0, 1. `is_zero(b)` -> `Bool`.
- `gcd(a, b)` -> `Big`: never negative; `gcd(0, 0)` is 0; signs are ignored.
- `to_hex(b)` -> `Text`: lowercase, `-` for negatives, no `0x`, zero is `"0"`. `from_hex(text)` -> `Big fails Text`: optional sign, then hex digits in either case; no `0x`, no underscores, empty fails.

## Dec (exact decimal)
`bignum.Dec(coef, scale)` means `coef / 10^scale`, `scale >= 0`. `12.340` is `coef 12340, scale 3`: the scale is kept as written, and formatting shows exactly `scale` places. Build with `dec_parse`, `dec_from_int`, or `dec(coef, scale)` (a negative scale becomes 0).
- `dec_parse(text)` -> `Dec fails Text`: optional sign, digits, and optionally `.` with digits on both sides (`.5` and `1.` fail). No exponent, no underscores.
- `dec_to_text(d)` -> `Text`: `-0.05`, `12.340`, `7` (no point when scale is 0). A zero value never shows a minus.
- `dec_add(a, b)`, `dec_sub(a, b)`: result scale is the larger scale. `dec_mul(a, b)`: result scale is the sum. All exact. `dec_neg(d)`.
- `dec_cmp(a, b)` -> -1, 0, 1, by value (`2.0` equals `2.00`).
- `dec_rescale(d, scale, mode)` -> `Dec`: a larger scale is exact; a smaller one rounds by `mode`.
- `dec_div(a, b, scale, mode)` -> `Dec fails Text`: `a / b` rounded to `scale` places (a negative scale becomes 0); zero divisor fails with `bignum.dec_div: division by zero`.
- Modes: `HalfEven` nearest, ties to the even last digit (2.345 -> 2.34, 2.355 -> 2.36); `HalfUp` nearest, ties away from zero (2.345 -> 2.35, -2.345 -> -2.35); `Down` toward zero, cut off (-2.349 -> -2.34).

```
use bignum

rule main(sys) fails Text
    a = bignum.parse("123456789012345678901234567890")?
    b = bignum.parse("987654321")?
    p = bignum.divmod(a, b)?
    sys.print(f"{bignum.to_text(p.q)} r {bignum.to_text(p.r)}")
    price = bignum.dec_parse("19.99")?
    tax = bignum.dec_div(price, bignum.dec_from_int(12), 2, bignum.HalfEven)?
    sys.print(bignum.dec_to_text(tax))
end
```

## Limits
- Base 10^9 limbs: a limb product is below 10^18 and adding a limb and a carry stays below 9.2 * 10^18, so no step can overflow Int. `divmod_small` internals use divisors up to 2^31 only.
- Size is bounded only by memory. Multiply is O(n*m) in limbs: about 0.35 ms for 200 digits by 200 digits; division of 338 digits by 96 digits about 0.3 ms.
- `pow` with a huge exponent on a big base runs for as long as it takes and allocates accordingly; there is no cap. Hex conversion is O(n^2).
- Not in v0.1: roots, modular pow, primality, Karatsuba, exponent notation for Dec, Dec rounding modes other than the three above, `Float` conversion, no operators.
