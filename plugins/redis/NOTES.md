# redis plugin notes

## Admission check (`docs/ADMISSION.md`)
- **Passes admission:** A Redis client speaking RESP2 over TCP/TLS cannot be built from existing core features without a dedicated wire-protocol implementation; it takes `net.Net` explicitly, uses `tls` for encryption, works offline over `net.fake()`, and exposes typed `redis.Value` and `redis.Error` types.

## Design & assumptions
- **Variant names:** Prefixed with `Rd` (`RdTlsOff`/`RdTlsRequire`, `RdServer`..`RdMisuse`, `RdSimple`..`RdArray`) so programs can `use redis` alongside `postgres`, `mysql`, `sqlite`, or `tls` without variant-name collisions.
- **Error handling on `command` vs `pipeline`:** Top-level `command` / typed helpers turn a RESP2 `-ERR` reply into `Fail(RdServer(msg))` (leaving the connection usable). Inside `pipeline`, each `-ERR` reply is returned as `RdErr(msg)` in the `[Value]` list so other pipelined replies are preserved.
- **`set` expiry:** `set(n, db, key, val, ttl_ms)` omits `PX` when `ttl_ms <= 0` and sends `PX <ttl_ms>` when `ttl_ms > 0`.
- **`files` in `plugin.json`:** Left with placeholder hashes as instructed (`hua pin` is not run).
