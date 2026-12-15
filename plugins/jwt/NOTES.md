# jwt plugin notes

## Admission check (`docs/ADMISSION.md`)
- **Passes admission:** JWT encoding/verification with HS256/HS384/HS512, unpadded base64url, constant-time signature comparison, `alg: none` rejection, and `exp`/`nbf`/`iat`/`iss`/`aud` validation against a caller-supplied clock cannot be built in a few lines of core Hooah (core `hash` lacks HMAC-SHA-384 and HMAC-SHA-512, and core `base64` is standard padded base64). It has no capabilities (`needs: []`) and never reads the system clock.

## Design & assumptions
- **Variant names:** Prefixed with `Jwt` (`JwtHS256`..`JwtHS512`, `JwtMalformed`..`JwtMisuse`) to avoid clashes across modules.
- **Time:** All time checks (`exp`, `nbf`, `iat`) use the caller-supplied `now_sec` (Unix seconds). `exp <= now_sec - leeway_sec` is expired; `nbf > now_sec + leeway_sec` is not yet valid; `iat > now_sec + leeway_sec` is rejected as issued in the future.
- **`aud` claim:** Accepts either a JSON string (`"aud": "app"`) or a JSON array of strings (`"aud": ["app", "other"]`).
- **`files` in `plugin.json`:** Left with placeholder hashes as instructed (`hua pin` is not run).
