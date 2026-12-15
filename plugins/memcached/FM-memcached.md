# FM-memcached

`use memcached` is a Memcached text-protocol client written in pure Hooah (no native library): it speaks the Memcached ASCII protocol over `net.Net` and uses `tls` for encryption. It needs `net` (from `main`: `sys.net`; tests use `net.fake()`) and requires `tls 0.1.0`. One connection is a `memcached.Client`, holding the socket, optional `tls.Conn`, and size limits, with no buffered bytes left between calls. Every network call takes `net.Net` (`sys.net`) first.

- **Types:**
  - `TlsMode`: `McTlsOff`, `McTlsRequire` (default).
  - `Options`: connection settings (`tls_mode TlsMode`, `roots Bytes`, `insecure Bool`, `timeout_ms Int`, `max_value Int`, `max_items Int`).
  - `Error`:
    - `McServer(why Text)` — server answered `ERROR`, `CLIENT_ERROR ...`, or `SERVER_ERROR ...`.
    - `McTls(why Text)` — TLS handshake failed or certificate/hostname verification failed.
    - `McNet(why Text)` — TCP address, connect, or socket I/O failure.
    - `McTimeout(why Text)` — server did not answer within `timeout_ms`.
    - `McClosed(why Text)` — peer closed the connection or socket is closed.
    - `McProtocol(why Text)` — unexpected reply line, malformed `VALUE`/`STAT` header, or missing `\r\n` terminator.
    - `McBadValue(why Text)` — response line is not valid UTF-8.
    - `McTooBig(why Text)` — response line exceeded `65536` bytes, value exceeded `max_value`, or `multi_get`/`stats` exceeded `max_items`.
    - `McMisuse(why Text)` — empty `host`, invalid key (empty, > 250 bytes, or containing spaces/control chars), or negative `incr`/`decr` delta.
  - `Item`: retrieved item (`key Text`, `value Bytes`, `flags Int`, `cas Int`; `cas` is `0` for `get`/`multi_get`).
  - `Client`: connection handle (`sock Int`, `conn tls.Conn?`, `host Text`, `timeout_ms Int`, `max_value Int`, `max_items Int`).

- **Options & Defaults:**
  - `options() Options` — defaults: `tls_mode McTlsRequire`, `roots tls.default_options().roots`, `insecure false`, `timeout_ms 30000` (30 s per wait), `max_value 16777216` (16 MB), `max_items 100000`.
  - `with_tls(o Options, mode TlsMode) Options` — sets `McTlsOff` or `McTlsRequire`.
  - `with_roots(o Options, pem Bytes) Options` — trusts `pem` certificates instead of bundled Mozilla roots.
  - `insecure_for_tests(o Options) Options` — disables certificate and hostname verification while still encrypting.
  - `with_timeout(o Options, ms Int) Options` — per-wait timeout in ms (`0` or less becomes `-1`, no limit).
  - `with_limits(o Options, max_value Int, max_items Int) Options` — caps value payload size and maximum items per `multi_get`/`stats`.

- **Connect, TLS & Session:**
  - `connect(n net.Net, host Text, port Int, o Options) Client fails Error` — connects TCP and upgrades TLS if `McTlsRequire`.
  - `close(n net.Net, mc Client)` — sends `quit\r\n` and closes; never fails.
  - `new_client(sock Int, host Text, o Options) Client` — wraps an already-connected socket (for tests/stepwise TLS).
  - `start_tls(mc Client, o Options) Client fails Error`, `tls_step(n net.Net, mc Client, ms Int) Bool fails Error`, `finish_tls(n net.Net, mc Client) Client fails Error`, `attach(n net.Net, sock Int, host Text, o Options) Client fails Error`.

- **Commands:**
  - `get(n net.Net, mc Client, key Text) Item? fails Error`, `gets(n net.Net, mc Client, key Text) Item? fails Error` (`gets` populates `Item.cas`).
  - `multi_get(n net.Net, mc Client, keys [Text]) {Text: Item} fails Error`, `multi_gets(n net.Net, mc Client, keys [Text]) {Text: Item} fails Error`.
  - `set(n net.Net, mc Client, key Text, value Bytes, flags Int, exptime Int) Bool fails Error`, `add(...)`, `replace(...)`, `append(n, mc, key, value)`, `prepend(n, mc, key, value)`, `cas(n, mc, key, value, flags, exptime, cas_token)` (`true` on `STORED`, `false` on `NOT_STORED`/`EXISTS`/`NOT_FOUND`).
  - `delete(n net.Net, mc Client, key Text) Bool fails Error` (`true` on `DELETED`, `false` on `NOT_FOUND`).
  - `incr(n net.Net, mc Client, key Text, delta Int) Int? fails Error`, `decr(n net.Net, mc Client, key Text, delta Int) Int? fails Error` (`Absent` on `NOT_FOUND`).
  - `touch(n net.Net, mc Client, key Text, exptime Int) Bool fails Error`.
  - `flush_all(n net.Net, mc Client, delay Int) Nothing fails Error`, `version(n net.Net, mc Client) Text fails Error`, `stats(n net.Net, mc Client, arg Text) {Text: Text} fails Error`.
  - `error_text(e Error) Text`.

- **Not supported:** Memcached binary protocol, SASL authentication, UDP, `noreply` pipelined writes, consistent hashing/pools, OS certificate store (use `with_roots`).

- **Common mistakes:**
  - Passing keys with spaces, newlines, or length > 250 bytes (rejected with `McMisuse` before sending).
  - Passing `value.len > max_value` to `set`/`add`/`replace` (rejected with `McTooBig`).
  - Calling `cas` with a `cas_token` obtained from `get` instead of `gets` (`get` sets `Item.cas = 0`; use `gets` or `multi_gets`).
  - Passing a negative `delta` to `incr`/`decr` (rejected with `McMisuse`).
  - Putting quotes inside `f"..."` when formatting `Item.value` (bind to a variable first).

### Examples

1. Connect, set, and get:
```
use memcached

rule main(sys) fails Text
    o = memcached.with_tls(memcached.options(), memcached.McTlsOff)
    mc = memcached.connect(sys.net, "127.0.0.1", 11211, o).or_err("connect failed")?
    _ = memcached.set(sys.net, mc, "greeting", Bytes("hello"), 0, 60).or_err("set failed")?
    got = memcached.get(sys.net, mc, "greeting").or_err("get failed")?
    when got
        Absent => sys.print("miss")
        Hold(it) => sys.print(it.value.as_text.or(""))
    end
    memcached.close(sys.net, mc)
    Pass(Nothing)
end
```

2. Error handling:
```
use memcached

rule handle_err(e memcached.Error) Text
    when e
        memcached.McServer(why) => f"server: {why}"
        memcached.McMisuse(why) => f"bad arg: {why}"
        _ => memcached.error_text(e)
    end
end

>> handle_err(memcached.McServer("CLIENT_ERROR bad data chunk")) == "server: CLIENT_ERROR bad data chunk"
>> handle_err(memcached.McMisuse("memcached key must be 1..250 bytes")) == "bad arg: memcached key must be 1..250 bytes"
>> handle_err(memcached.McTooBig("value size 5000 is outside 0..1024")) == "too big: value size 5000 is outside 0..1024"
```

3. Offline `gets` + `cas` with `net.fake()`:
```
use memcached

rule offline_cas() Text
    n = net.fake()
    l = n.listen("mc:11211").or(0)
    c = n.connect("mc:11211", 0).or(0)
    s = n.accept(l, 0).or(0)
    mc = memcached.new_client(c, "mc", memcached.with_tls(memcached.options(), memcached.McTlsOff))
    _ = n.write(s, Bytes("VALUE k 0 3 42\r\nold\r\nEND\r\n"))
    it = memcached.gets(n, mc, "k").or(Absent)
    when it
        Absent => "miss"
        Hold(x) =>
            _ = n.write(s, Bytes("STORED\r\n"))
            ok = memcached.cas(n, mc, "k", Bytes("new"), 0, 60, x.cas).or(false)
            memcached.close(n, mc)
            f"cas={x.cas} ok={ok}"
    end
end

>> offline_cas() == "cas=42 ok=true"
```

4. TLS with custom certificate roots:
```
use memcached

rule main(sys) fails Text
    pem = sys.files.read_bytes("/etc/ssl/mc-ca.pem").or_err("cannot read CA")?
    o = memcached.with_roots(memcached.options(), pem)
    o = memcached.with_tls(o, memcached.McTlsRequire)
    mc = memcached.connect(sys.net, "cache.internal", 11212, o).or_err("tls connect failed")?
    ver = memcached.version(sys.net, mc).or_err("version failed")?
    sys.print(ver)
    memcached.close(sys.net, mc)
    Pass(Nothing)
end
```
