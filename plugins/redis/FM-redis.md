# FM-redis

`use redis` is a Redis RESP2 client written in pure Hooah (no native client library): it speaks the RESP2 protocol over `net.Net` and uses the `tls` plugin for encryption. It needs `net` (from `main`: `sys.net`; tests use `net.fake()`) and requires `tls 0.1.0`. One connection is a `redis.Db`, holding the socket, optional `tls.Conn`, and limits, with no buffered bytes left between calls: a call reads its own replies and no byte more, so replies that are already there wait for the calls that follow. Every network call takes `net.Net` (`sys.net`) first.

- **Types:**
  - `TlsMode`: `RdTlsOff`, `RdTlsRequire` (default).
  - `Options`: connection settings (`user Text`, `password Text`, `db Int`, `tls_mode TlsMode`, `roots Bytes`, `insecure Bool`, `timeout_ms Int`, `max_bulk Int`, `max_array Int`, `max_depth Int`).
  - `Error`:
    - `RdServer(why Text)` — server replied with `-ERR ...` on a single command (leaves the connection usable).
    - `RdAuth(why Text)` — server rejected `AUTH` during `connect`/`attach`/`auth`.
    - `RdTls(why Text)` — TLS handshake failed or certificate/hostname verification failed.
    - `RdNet(why Text)` — TCP address, connect, or socket I/O failure.
    - `RdTimeout(why Text)` — server did not answer within `timeout_ms`.
    - `RdClosed(why Text)` — peer closed the connection or socket is closed.
    - `RdProtocol(why Text)` — unknown RESP2 prefix, invalid integer/length, missing `\r\n`, or unexpected reply type.
    - `RdBadValue(why Text)` — RESP2 line, `GET` text, or `HGETALL` field name is not valid UTF-8.
    - `RdTooBig(why Text)` — bulk string exceeded `max_bulk`, array exceeded `max_array`, or nesting exceeded `max_depth`; also a line (simple string, error, number) over 64 KB.
    - `RdMisuse(why Text)` — invalid caller argument (empty `host`, empty command arguments, or empty `vals`/`members` in `lpush`/`rpush`/`sadd`).
  - `Value`: `RdSimple(s Text)` (`+`), `RdErr(msg Text)` (`-`), `RdInt(n Int)` (`:`), `RdBulk(b Bytes)` (`$`), `RdNil` (`$-1` / `*-1`), `RdArray(items [Value])` (`*`).
  - `Db`: connection handle (`sock Int`, `conn tls.Conn?`, `host Text`, `timeout_ms Int`, `max_bulk Int`, `max_array Int`, `max_depth Int`).

- **Options & Defaults:**
  - `options() Options` — defaults: `user ""`, `password ""`, `db 0`, `tls_mode RdTlsRequire`, `roots tls.default_options().roots` (bundled Mozilla roots), `insecure false`, `timeout_ms 30000` (30 s per wait), `max_bulk 67108864` (64 MB), `max_array 1000000`, `max_depth 64`.
  - `with_password(o Options, password Text) Options` — sets password-only `AUTH`.
  - `with_auth(o Options, user Text, password Text) Options` — sets ACL `AUTH user password`.
  - `with_db(o Options, db Int) Options` — runs `SELECT db` on connect when `db > 0`.
  - `with_tls(o Options, mode TlsMode) Options` — sets `RdTlsOff` or `RdTlsRequire`.
  - `with_roots(o Options, pem Bytes) Options` — trusts `pem` certificates instead of the bundled Mozilla roots.
  - `insecure_for_tests(o Options) Options` — disables certificate and hostname checks while still encrypting (throwaway test servers only).
  - `with_timeout(o Options, ms Int) Options` — per-wait timeout in ms (`0` or less becomes `-1`, no limit).
  - `with_limits(o Options, max_bulk Int, max_array Int, max_depth Int) Options` — caps bulk string size, array item count, and array nesting depth.

- **Connect, TLS & Low-Level:**
  - `connect(n net.Net, host Text, port Int, o Options) Db fails Error` — connects TCP, upgrades TLS if `RdTlsRequire`, runs `AUTH` if `password != ""`, and runs `SELECT` if `db > 0`.
  - `close(n net.Net, db Db)` — sends `QUIT` and closes the socket/TLS session; never fails; call at most once per connection.
  - `new_db(sock Int, host Text, o Options) Db` — wraps an already-connected socket (for tests/stepwise setup).
  - `start_tls(db Db, o Options) Db fails Error` — attaches a `tls.Conn` client session to `db` without running the handshake yet.
  - `tls_step(n net.Net, db Db, ms Int) Bool fails Error` — advances the TLS handshake once (`ms` 0 = non-blocking); returns `true` when done.
  - `finish_tls(n net.Net, db Db) Db fails Error` — loops `tls_step` until the TLS handshake finishes.
  - `attach(n net.Net, sock Int, host Text, o Options) Db fails Error` — runs TLS upgrade, `AUTH`, and `SELECT` on an already-connected socket; closes on failure.
  - `encode_command(args [Bytes]) Bytes` — encodes a command as a RESP2 array of bulk strings.

- **Generic Commands & Pipelining:**
  - `command(n net.Net, db Db, args [Bytes]) Value fails Error` — sends one command; `-ERR` becomes `Fail(RdServer(msg))`.
  - `cmd(n net.Net, db Db, args [Text]) Value fails Error` — `Text` convenience wrapper for `command`.
  - `pipeline(n net.Net, db Db, cmds [[Bytes]]) [Value] fails Error` — sends all commands in one write and reads `cmds.len` replies in order; `-ERR` replies are returned as `RdErr(msg)` items.
  - `pipeline_text(n net.Net, db Db, cmds [[Text]]) [Value] fails Error` — `Text` convenience wrapper for `pipeline`.

- **Typed Helpers:**
  - `ping(n net.Net, db Db) Text fails Error` — sends `PING`, returns reply text (`"PONG"`).
  - `auth(n net.Net, db Db, user Text, password Text) Nothing fails Error` — sends `AUTH [user] password` (`RdAuth` on failure).
  - `select(n net.Net, db Db, index Int) Nothing fails Error` — sends `SELECT index`.
  - `get(n net.Net, db Db, key Text) Bytes? fails Error` — `GET key`, `Absent` on `RdNil`.
  - `get_text(n net.Net, db Db, key Text) Text? fails Error` — `GET key` decoded as UTF-8 (`RdBadValue` on invalid UTF-8).
  - `set(n net.Net, db Db, key Text, val Bytes, ttl_ms Int) Nothing fails Error` — `SET key val` (adds `PX ttl_ms` when `ttl_ms > 0`).
  - `set_text(n net.Net, db Db, key Text, val Text, ttl_ms Int) Nothing fails Error` — `Text` wrapper for `set`.
  - `del(n net.Net, db Db, keys [Text]) Int fails Error` — `DEL keys...`, returns count deleted (`0` if `keys` is empty).
  - `exists(n net.Net, db Db, keys [Text]) Int fails Error` — `EXISTS keys...`, returns count present (`0` if `keys` is empty).
  - `incr(n net.Net, db Db, key Text) Int fails Error`, `decr(n net.Net, db Db, key Text) Int fails Error`.
  - `expire(n net.Net, db Db, key Text, seconds Int) Bool fails Error` — `EXPIRE key seconds`.
  - `ttl(n net.Net, db Db, key Text) Int fails Error` — `TTL key` (`-1` no expiry, `-2` missing).
  - `lpush(n net.Net, db Db, key Text, vals [Bytes]) Int fails Error`, `rpush(n net.Net, db Db, key Text, vals [Bytes]) Int fails Error` — fail with `RdMisuse` if `vals` is empty.
  - `lpop(n net.Net, db Db, key Text) Bytes? fails Error`, `rpop(n net.Net, db Db, key Text) Bytes? fails Error`.
  - `lrange(n net.Net, db Db, key Text, start Int, stop Int) [Bytes] fails Error`.
  - `hset(n net.Net, db Db, key Text, field Text, val Bytes) Int fails Error`, `hget(n net.Net, db Db, key Text, field Text) Bytes? fails Error`, `hgetall(n net.Net, db Db, key Text) {Text: Bytes} fails Error`.
  - `sadd(n net.Net, db Db, key Text, members [Bytes]) Int fails Error` (fails with `RdMisuse` if `members` is empty), `smembers(n net.Net, db Db, key Text) [Bytes] fails Error`.
  - `publish(n net.Net, db Db, channel Text, message Bytes) Int fails Error`.

- **Errors:**
  - `error_text(e Error) Text` — formats any `redis.Error` as a one-line string.

- **Not supported:** pub/sub subscribing (`SUBSCRIBE`/`PSUBSCRIBE`), cluster, sentinel, streams, Lua scripting, RESP3, connection pools, OS certificate store (pass custom roots via `with_roots`).

- **Common mistakes:**
  - Ignoring `-ERR` inside `pipeline` (in `pipeline`, server errors come back as `RdErr(msg)` elements in `[Value]`, not `Fail(RdServer(...))`).
  - Calling `lpush`, `rpush`, or `sadd` with an empty list (returns `Fail(RdMisuse(...))`).
  - Using `get_text` on binary data that is not UTF-8 (returns `Fail(RdBadValue(...))`; use `get` for arbitrary `Bytes`).
  - Passing `ttl_ms <= 0` to `set` expecting immediate expiry (`ttl_ms <= 0` omits `PX` and sets the key with no expiry).
  - Using `Db` after a transport/protocol error (only `RdServer` leaves `Db` usable; all other errors abort the connection).
  - Putting quotes inside `f"..."` when formatting replies (bind expressions with string literals to variables first).

### Examples

1. Connect with ACL auth, set, and get:
```
use redis

rule main(sys) fails Text
    o = redis.with_auth(redis.options(), "alice", "secret")
    db = redis.connect(sys.net, "redis.example.org", 6379, o).or_err("connect failed")?
    redis.set_text(sys.net, db, "greeting", "hello", 0).or_err("set failed")?
    val = redis.get_text(sys.net, db, "greeting").or_err("get failed")?.or("(nil)")
    sys.print(val)
    redis.close(sys.net, db)
    Pass(Nothing)
end
```

2. Error handling:
```
use redis

rule handle_err(e redis.Error) Text
    when e
        redis.RdServer(msg) => f"redis error: {msg}"
        redis.RdAuth(msg) => f"auth rejected: {msg}"
        _ => redis.error_text(e)
    end
end

>> handle_err(redis.RdServer("ERR wrong number of arguments")) == "redis error: ERR wrong number of arguments"
>> handle_err(redis.RdAuth("WRONGPASS invalid")) == "auth rejected: WRONGPASS invalid"
>> handle_err(redis.RdTooBig("RESP2 bulk string of 2000 bytes exceeds limit 1024")) == "too big: RESP2 bulk string of 2000 bytes exceeds limit 1024"
```

3. Offline test with `net.fake()` and hand-built RESP2 wire bytes:
```
use redis

rule offline_get() Text
    n = net.fake()
    l = n.listen("rd:6379").or(0)
    c = n.connect("rd:6379", 0).or(0)
    s = n.accept(l, 0).or(0)
    _ = n.write(s, Bytes("+OK\r\n"))
    o = redis.with_tls(redis.with_password(redis.options(), "pw"), redis.RdTlsOff)
    when redis.attach(n, c, "rd", o)
        Fail(e) => return redis.error_text(e)
        Pass(db) =>
            _ = n.write(s, Bytes("$5\r\nhello\r\n"))
            v = redis.get_text(n, db, "greeting").or(Absent).or("")
            redis.close(n, db)
            return v
    end
end

>> offline_get() == "hello"
```

4. TLS with custom certificate roots:
```
use redis

rule main(sys) fails Text
    pem = sys.files.read_bytes("/etc/ssl/redis-ca.pem").or_err("cannot read CA")?
    o = redis.with_roots(redis.with_password(redis.options(), "secret"), pem)
    o = redis.with_tls(o, redis.RdTlsRequire)
    db = redis.connect(sys.net, "redis.internal", 6379, o).or_err("tls connect failed")?
    pong = redis.ping(sys.net, db).or_err("ping failed")?
    sys.print(pong)
    redis.close(sys.net, db)
    Pass(Nothing)
end
```

5. Pipelining multiple commands:
```
use redis

rule offline_pipeline() Text
    n = net.fake()
    l = n.listen("rd:6379").or(0)
    c = n.connect("rd:6379", 0).or(0)
    s = n.accept(l, 0).or(0)
    _ = n.write(s, Bytes("+OK\r\n:42\r\n-ERR bad\r\n"))
    db = redis.new_db(c, "rd", redis.with_tls(redis.options(), redis.RdTlsOff))
    cmds = [["SET", "k", "1"], ["INCR", "k"], ["BAD"]]
    when redis.pipeline_text(n, db, cmds)
        Fail(e) => return redis.error_text(e)
        Pass(vs) =>
            r0 = vs[0] == redis.RdSimple("OK")
            r1 = vs[1] == redis.RdInt(42)
            r2 = vs[2] == redis.RdErr("ERR bad")
            return f"{r0} {r1} {r2}"
    end
end

>> offline_pipeline() == "true true true"
```
