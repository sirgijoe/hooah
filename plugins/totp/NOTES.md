# totp plugin notes

## Admission check (`docs/ADMISSION.md`)
- **Passes admission:** HOTP (RFC 4226) and TOTP (RFC 6238) with SHA1/SHA256/SHA512, RFC 4648 Base32 encode/decode, `otpauth://` URI build/parse, and constant-time code verification against a caller-supplied timestamp cannot be built in a few lines of core Hooah (core `hash` lacks Base32, HMAC-SHA1, and HMAC-SHA512). It has `needs: []` and never reads the system clock.

## Design & assumptions
- **Variant names:** Prefixed with `Otp` (`OtpSha1`/`OtpSha256`/`OtpSha512`, `OtpBadBase32`..`OtpMisuse`) to avoid clashes across modules.
- **Time:** `totp` and `verify_totp` take `now_sec Int` from the caller; the plugin never accesses the system clock.
- **Limits:** `digits` must be `6..8` (default `6`), `period` must be `1..86400` (default `30`), `window` must be `0..100` (default `1`), `counter >= 0`, `now_sec >= 0`.
- **`files` in `plugin.json`:** Left with placeholder hashes as instructed (`hua pin` is not run).
