# mqtt plugin notes

## Admission check (`docs/ADMISSION.md`)
- **Passes admission:** An MQTT 3.1.1 client over TCP/TLS cannot be built from existing core features without a dedicated wire-protocol implementation; it takes `net.Net` and `rand.Source` explicitly, uses `tls` for encryption, works offline over `net.fake()`, and exposes typed `mqtt.Error`, `mqtt.Message`, and `mqtt.Client` types.

## Design & assumptions
- **Variant names:** Prefixed with `Mq` (`MqTlsOff`/`MqTlsRequire`, `MqConnack`..`MqSubFailed`) so programs can `use mqtt` alongside other network plugins without variant-name collisions.
- **Packet IDs:** `mqtt.Client` holds `rng rand.Source` and draws non-zero 16-bit packet IDs (`1..65535`) for QoS 1 `PUBLISH`, `SUBSCRIBE`, and `UNSUBSCRIBE`.
- **QoS 1 receive:** `recv(n, client)` automatically sends `PUBACK` for incoming QoS 1 `PUBLISH` packets before returning `Message`.
- **Out of scope:** QoS 2, MQTT 5, WebSockets, persistence.
- **`files` in `plugin.json`:** Left with placeholder hashes as instructed (`hua pin` is not run).
