# FM-mqtt

`use mqtt` is an MQTT 3.1.1 client written in pure Hooah (no native client library): it speaks MQTT 3.1.1 over `net.Net` and uses the `tls` plugin for encryption. It needs `net` and `rand` (both come from `main`: `sys.net`, `sys.random`; tests use `net.fake()` and `rand.fake(seed)`) and requires `tls 0.1.0`. One connection is an `mqtt.Client`, holding the socket, optional `tls.Conn`, `rand.Source` (used to draw non-zero 16-bit packet IDs), limits, and the messages that arrived while another call waited for its answer (`recv` gives them out first). Every network call takes `net.Net` (`sys.net`) first.

- **Types:**
  - `TlsMode`: `MqTlsOff`, `MqTlsRequire` (default).
  - `Will`: Last Will and Testament (`topic Text`, `payload Bytes`, `qos Int`, `retain Bool`).
  - `Options`: connection settings (`client_id Text`, `clean_session Bool`, `keepalive Int`, `username Text`, `password Text`, `will Will?`, `tls_mode TlsMode`, `roots Bytes`, `insecure Bool`, `timeout_ms Int`, `max_packet Int`).
  - `Error`:
    - `MqConnack(code Int, why Text)` — broker rejected `CONNECT` with return code `1..5` (unacceptable protocol, identifier rejected, server unavailable, bad user/password, not authorized).
    - `MqSubFailed(why Text)` — broker returned `0x80` (failure) in `SUBACK` for a topic filter.
    - `MqTls(why Text)` — TLS handshake failed or certificate/hostname verification failed.
    - `MqNet(why Text)` — TCP address, connect, or socket I/O failure.
    - `MqTimeout(why Text)` — broker did not answer within `timeout_ms`.
    - `MqClosed(why Text)` — peer closed the connection or socket is closed.
    - `MqProtocol(why Text)` — unknown packet type, malformed remaining-length varint, packet ID mismatch, unexpected packet type, or unsupported QoS.
    - `MqBadValue(why Text)` — incoming `PUBLISH` topic is not valid UTF-8.
    - `MqTooBig(why Text)` — incoming packet remaining length exceeded `max_packet`.
    - `MqMisuse(why Text)` — invalid caller argument (empty `host`, `keepalive` outside `0..65535`, `password` set without `username`, unsupported QoS `!= 0, 1`, empty `topic` in `publish`, or empty `filters` in `subscribe`/`unsubscribe`).
  - `Message`: incoming `PUBLISH` (`topic Text`, `payload Bytes`, `qos Int`, `retain Bool`, `dup Bool`).
  - `Client`: connection handle (`sock Int`, `conn tls.Conn?`, `rng rand.Source`, `host Text`, `timeout_ms Int`, `max_packet Int`, `session_present Bool`, `held net.Net`, `held_in Int`, `held_out Int`: a queue in memory, for the plugin only). Copies of a `Client` share the queue. A client takes three of the 128 sockets a program can have open (one real, two for the queue).

- **Options & Defaults:**
  - `options(client_id Text) Options` — defaults: `clean_session true`, `keepalive 60`, `username ""`, `password ""`, `will Absent`, `tls_mode MqTlsRequire`, `roots tls.default_options().roots` (bundled Mozilla roots), `insecure false`, `timeout_ms 30000` (30 s per wait), `max_packet 16777216` (16 MB).
  - `with_clean_session(o Options, clean Bool) Options` — sets the Clean Session flag.
  - `with_keepalive(o Options, seconds Int) Options` — sets keepalive interval in seconds (`0..65535`).
  - `with_auth(o Options, username Text, password Text) Options` — sets `username` and `password`.
  - `with_will(o Options, topic Text, payload Bytes, qos Int, retain Bool) Options` — sets Last Will (`qos` 0 or 1).
  - `with_tls(o Options, mode TlsMode) Options` — sets `MqTlsOff` or `MqTlsRequire`.
  - `with_roots(o Options, pem Bytes) Options` — trusts `pem` certificates instead of the bundled Mozilla roots.
  - `insecure_for_tests(o Options) Options` — disables certificate and hostname checks while still encrypting (throwaway test servers only).
  - `with_timeout(o Options, ms Int) Options` — per-wait timeout in ms (`0` or less becomes `-1`, no limit).
  - `with_max_packet(o Options, max_packet Int) Options` — caps incoming packet remaining length in bytes.

- **Connect, TLS & Session:**
  - `connect(n net.Net, rng rand.Source, host Text, port Int, o Options) Client fails Error` — connects TCP, upgrades TLS if `MqTlsRequire`, sends `CONNECT`, and waits for `CONNACK`.
  - `disconnect(n net.Net, cl Client)` — sends `DISCONNECT` (`0xE0 0x00`) and closes the socket/TLS session; never fails.
  - `new_client(sock Int, rng rand.Source, host Text, o Options) Client` — wraps an already-connected socket before `CONNECT` (for tests/stepwise setup).
  - `start_tls(cl Client, o Options) Client fails Error` — attaches a `tls.Conn` client session to `cl` without running the handshake yet.
  - `tls_step(n net.Net, cl Client, ms Int) Bool fails Error` — advances the TLS handshake once (`ms` 0 = non-blocking); returns `true` when done.
  - `finish_tls(n net.Net, cl Client) Client fails Error` — loops `tls_step` until the TLS handshake finishes.
  - `attach(n net.Net, rng rand.Source, sock Int, host Text, o Options) Client fails Error` — runs TLS upgrade, `CONNECT`, and `CONNACK` on an already-connected socket; closes on failure.

- **Publish, Subscribe, Ping & Receive:**
  - `publish(n net.Net, cl Client, topic Text, payload Bytes, qos Int, retain Bool) Nothing fails Error` — sends `PUBLISH` (QoS 0 or 1); for QoS 1, waits for `PUBACK` with matching packet ID.
  - `subscribe(n net.Net, cl Client, filters [Text], qos Int) [Int] fails Error` — sends `SUBSCRIBE` (QoS 0 or 1) and returns granted QoS codes; fails with `MqSubFailed` on `0x80`.
  - `unsubscribe(n net.Net, cl Client, filters [Text]) Nothing fails Error` — sends `UNSUBSCRIBE` and waits for `UNSUBACK` with matching packet ID.
  - `ping(n net.Net, cl Client) Nothing fails Error` — sends `PINGREQ` and waits for `PINGRESP`.
  - `recv(n net.Net, cl Client) Message fails Error` — reads the next incoming `PUBLISH` (skipping `PINGRESP`); automatically sends `PUBACK` for incoming QoS 1 messages.
  - `waiting(cl Client) Bool` — has a message come while `publish` (QoS 1), `subscribe`, `unsubscribe` or `ping` waited for its answer? Such messages are kept in order, also when that call failed, and `recv` returns them first, without waiting (a QoS 1 one is acknowledged then, so it still needs the connection). A program that waits with `n.wait([cl.sock], ms)` checks `waiting(cl)` too. One call keeps at most 10,000 messages or about 64 MB, then fails with `MqProtocol`.

- **Errors:**
  - `error_text(e Error) Text` — formats any `mqtt.Error` as a one-line string.

- **Not supported:** QoS 2, MQTT 5, WebSockets, offline message persistence, OS certificate store (pass custom roots via `with_roots`).

- **Common mistakes:**
  - Setting `password` without `username` in `with_auth` (MQTT 3.1.1 forbids a password flag without a username flag; returns `Fail(MqMisuse(...))`).
  - Passing QoS `2` to `publish`, `subscribe`, or `with_will` (only QoS `0` and `1` are supported; returns `Fail(MqMisuse(...))`).
  - Calling `publish` with an empty `topic` or `subscribe`/`unsubscribe` with an empty `filters` list (returns `Fail(MqMisuse(...))`).
  - Expecting `recv` to return non-`PUBLISH` packets (only `PUBLISH` is returned, `PINGRESP` is skipped, and other packet types fail with `MqProtocol`).
  - Using `Client` after a failed call (all errors except `MqSubFailed` abort the underlying socket).
  - Putting quotes inside `f"..."` when formatting `msg.payload.as_text.or("")` (bind the expression to a variable first).

### Examples

1. Connect with auth and Last Will, publish QoS 0, and disconnect:
```
use mqtt

rule main(sys) fails Text
    o = mqtt.with_auth(mqtt.options("sensor-1"), "user", "secret")
    o = mqtt.with_will(o, "sensors/1/status", Bytes("offline"), 1, true)
    cl = mqtt.connect(sys.net, sys.random, "broker.example.org", 8883, o).or_err("connect failed")?
    mqtt.publish(sys.net, cl, "sensors/1/temp", Bytes("22.5"), 0, false).or_err("publish failed")?
    mqtt.disconnect(sys.net, cl)
    Pass(Nothing)
end
```

2. Error handling:
```
use mqtt

rule describe_err(e mqtt.Error) Text
    when e
        mqtt.MqConnack(code, why) => f"broker refused ({code}): {why}"
        mqtt.MqSubFailed(why) => f"sub rejected: {why}"
        _ => mqtt.error_text(e)
    end
end

>> describe_err(mqtt.MqConnack(4, "bad user name or password")) == "broker refused (4): bad user name or password"
>> describe_err(mqtt.MqSubFailed("subscription rejected for filter `a/#`")) == "sub rejected: subscription rejected for filter `a/#`"
>> describe_err(mqtt.MqTooBig("MQTT packet of 200 bytes exceeds limit 100")) == "too big: MQTT packet of 200 bytes exceeds limit 100"
```

3. Offline test with `net.fake()` and hand-built `CONNACK` + `PINGRESP`:
```
use mqtt

rule offline_ping() Text
    n = net.fake()
    l = n.listen("mq:1883").or(0)
    c = n.connect("mq:1883", 0).or(0)
    s = n.accept(l, 0).or(0)
    _ = n.write(s, Bytes([32, 2, 0, 0]).or(Bytes("")))
    o = mqtt.with_tls(mqtt.options("demo"), mqtt.MqTlsOff)
    when mqtt.attach(n, rand.fake(1), c, "mq", o)
        Fail(e) => return mqtt.error_text(e)
        Pass(cl) =>
            _ = n.write(s, Bytes([208, 0]).or(Bytes("")))
            when mqtt.ping(n, cl)
                Fail(e2) => return mqtt.error_text(e2)
                Pass(_) =>
                    mqtt.disconnect(n, cl)
                    return "pong"
            end
    end
end

>> offline_ping() == "pong"
```

4. TLS with custom certificate roots:
```
use mqtt

rule main(sys) fails Text
    pem = sys.files.read_bytes("/etc/ssl/mqtt-ca.pem").or_err("cannot read CA")?
    o = mqtt.with_roots(mqtt.options("sensor-1"), pem)
    o = mqtt.with_tls(o, mqtt.MqTlsRequire)
    cl = mqtt.connect(sys.net, sys.random, "broker.internal", 8883, o).or_err("tls connect failed")?
    mqtt.ping(sys.net, cl).or_err("ping failed")?
    mqtt.disconnect(sys.net, cl)
    Pass(Nothing)
end
```

5. Publish QoS 1, subscribe, and receive QoS 1 with automatic `PUBACK`:
```
use mqtt

rule offline_pub_sub_recv() Text
    n = net.fake()
    l = n.listen("mq:1883").or(0)
    c = n.connect("mq:1883", 0).or(0)
    s = n.accept(l, 0).or(0)
    o = mqtt.with_tls(mqtt.options("dev-1"), mqtt.MqTlsOff)
    cl = mqtt.new_client(c, rand.fake(7), "mq", o)
    r_ref = rand.fake(7)
    pid1 = r_ref.int(1, 65535)
    _ = n.write(s, Bytes([64, 2, pid1 div 256, pid1 % 256]).or(Bytes("")))
    if mqtt.publish(n, cl, "sensors/t", Bytes("21"), 1, false).is_fail
        return "pub_fail"
    end
    _ = n.read(s, 65536, 0)
    pid2 = r_ref.int(1, 65535)
    _ = n.write(s, Bytes([144, 3, pid2 div 256, pid2 % 256, 1]).or(Bytes("")))
    granted = mqtt.subscribe(n, cl, ["sensors/#"], 1).or([])
    _ = n.read(s, 65536, 0)
    _ = n.write(s, Bytes([50, 7, 0, 1, 97, 0, 5, 111, 107]).or(Bytes("")))
    when mqtt.recv(n, cl)
        Fail(e) => return mqtt.error_text(e)
        Pass(msg) =>
            ack = n.read(s, 65536, 0).or(Bytes(""))
            return f"granted={granted[0]} topic={msg.topic} body={msg.payload.as_text.or("")} ack={ack == Bytes([64, 2, 0, 5]).or(Bytes(""))}"
    end
end

>> offline_pub_sub_recv() == "granted=1 topic=a body=ok ack=true"
```
