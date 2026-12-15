# memcached plugin notes

## Admission check (`docs/ADMISSION.md`)
- **Passes admission:** A Memcached text-protocol client over `net.Net` and `tls` cannot be built from existing core features; it takes `net.Net` explicitly, uses `tls` for encryption, works offline over `net.fake()`, and exposes typed `memcached.Error` and `memcached.Item` types.

## Design & assumptions
- **Variant names:** Prefixed with `Mc` (`McTlsOff`/`McTlsRequire`, `McServer`..`McMisuse`) so programs can `use memcached` alongside other plugins without variant-name collisions.
- **Keys:** Validated to be 1..250 bytes with no ASCII control chars or spaces (`McMisuse` otherwise).
- **Defaults:** `McTlsRequire`, `timeout_ms = 30000`, `max_value = 16777216` (16 MB), `max_items = 100000`.
- **`files` in `plugin.json`:** Left with placeholder hashes as instructed (`hua pin` is not run).
