# FM-totp

`use totp` is a pure-Hooah HOTP (RFC 4226) and TOTP (RFC 6238) authenticator library with RFC 4648 Base32 and `otpauth://` URI support. It requires no capabilities (`needs: []`) and never reads the system clock: callers pass Unix timestamps (`now_sec Int`) explicitly. Codes are compared in constant time.

- **Types:**
  - `Alg`: `OtpSha1` (default), `OtpSha256`, `OtpSha512`.
  - `Error`:
    - `OtpBadBase32(why Text)` — invalid Base32 character, bad `=` padding, or invalid quantum length.
    - `OtpBadUri(why Text)` — malformed `otpauth://` URI, missing `secret` or HOTP `counter`, or unsupported algorithm.
    - `OtpMisuse(why Text)` — empty secret, `digits` outside `6..8`, `period` outside `1..86400`, `window` outside `0..100`, or negative `counter`/`now_sec`.
  - `Options`: `alg Alg`, `digits Int`, `period Int`, `window Int`.
  - `UriInfo`: `kind Text` (`"totp"` or `"hotp"`), `label Text`, `issuer Text`, `secret Bytes`, `alg Alg`, `digits Int`, `period Int`, `counter Int`.

- **Options & Defaults:**
  - `options() Options` — defaults: `alg OtpSha1`, `digits 6`, `period 30`, `window 1`.
  - `with_alg(o Options, alg Alg) Options`, `with_digits(o Options, digits Int) Options`, `with_period(o Options, period Int) Options`, `with_window(o Options, window Int) Options`.

- **Base32, HOTP, TOTP & URIs:**
  - `base32_encode(b Bytes, pad Bool) Text` — RFC 4648 Base32 encoding.
  - `base32_decode(s Text) Bytes fails Error` — case-insensitive, ignores spaces, supports padded and unpadded input.
  - `hotp(secret Bytes, counter Int, digits Int, alg Alg) Text fails Error` — RFC 4226 HOTP code (`digits` in `6..8`).
  - `totp(secret Bytes, now_sec Int, o Options) Text fails Error` — RFC 6238 TOTP code at `now_sec`.
  - `verify_hotp(secret Bytes, code Text, counter Int, window Int, digits Int, alg Alg) Int? fails Error` — constant-time check across `counter..counter+window`; returns matched counter or `Absent`.
  - `verify_totp(secret Bytes, code Text, now_sec Int, o Options) Bool fails Error` — constant-time check across `step - window .. step + window`.
  - `build_uri(info UriInfo) Text fails Error`, `parse_uri(uri Text) UriInfo fails Error`.
  - `error_text(e Error) Text`.

- **Not supported:** Reading the system clock automatically, QR code rendering, Steam Guard / proprietary non-RFC alphabets.

- **Common mistakes:**
  - Passing `now_sec` in milliseconds instead of Unix seconds (produces wrong time steps).
  - Passing `digits` outside `6..8` (returns `Fail(OtpMisuse(...))`).
  - Passing an unpadded `secret` with invalid characters like `0` or `1` (Base32 alphabet uses `A-Z` and `2-7`; returns `OtpBadBase32`).
  - Using `OtpSha256` with a short 20-byte secret when a 32-byte secret is expected by RFC 6238 test vectors.

### Examples

1. Generate and verify a TOTP code:
```
use totp

rule generate_and_verify(now_sec Int) Bool fails totp.Error
    sec = totp.base32_decode("JBSWY3DPEHPK3PXP")?
    code = totp.totp(sec, now_sec, totp.options())?
    totp.verify_totp(sec, code, now_sec + 15, totp.options())
end

>> generate_and_verify(1700000000) == Pass(true)
```

2. Error handling:
```
use totp

rule check_b32(s Text) Text
    when totp.base32_decode(s)
        Fail(e) => totp.error_text(e)
        Pass(b) => f"ok len={b.len}"
    end
end

>> check_b32("MZXW6YTBOI") == "ok len=6"
>> check_b32("123") == "bad base32: invalid Base32 character `1`"
```

3. HOTP counter window verification:
```
use totp

rule hotp_step() Int? fails totp.Error
    sec = Bytes("12345678901234567890")
    code = totp.hotp(sec, 2, 6, totp.OtpSha1)?
    totp.verify_hotp(sec, code, 0, 5, 6, totp.OtpSha1)
end

>> hotp_step() == Pass(Hold(2))
```

4. `otpauth://` URI build and parse:
```
use totp

rule uri_roundtrip() Text fails totp.Error
    info = totp.UriInfo("totp", "alice@example.com", "App", Bytes("1234567890"), totp.OtpSha256, 8, 30, 0)
    uri = totp.build_uri(info)?
    parsed = totp.parse_uri(uri)?
    Pass(f"{parsed.label}:{parsed.digits}")
end

>> uri_roundtrip() == Pass("alice@example.com:8")
```
