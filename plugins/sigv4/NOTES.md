# sigv4 plugin notes

## Admission check (`docs/ADMISSION.md`)
- **Passes admission:** AWS Signature Version 4 (canonical URI normalization with RFC 3986 percent-encoding, canonical query sorting, canonical header lowercasing/whitespace collapsing, string-to-sign, 4-step HMAC-SHA256 signing key derivation, `Authorization` header, and presigned URL query signing) cannot be built in a few lines of core Hooah, can be built cleanly using the core `hash` module (`hash.sha256`, `hash.hmac_sha256`, `hash.hmac_sha256_raw`), requires no capabilities (`needs: []`), takes the time as a value from the caller, and does not send HTTP requests.

## Design & assumptions
- **Variant names:** Prefixed with `Aws` (`AwsMisuse`) to avoid clashes across modules.
- **No network or clock access:** The plugin computes signatures only; callers pass `amz_date` (`YYYYMMDDTHHMMSSZ`) and `Request` values and send requests themselves via `http.Client` if needed.
- **Presigned URLs:** `presign` uses `"UNSIGNED-PAYLOAD"` as the payload hash (standard for S3/query presigning) and validates `expires_sec` in `1..604800`.
- **`files` in `plugin.json`:** Left with placeholder hashes as instructed (`hua pin` is not run).
