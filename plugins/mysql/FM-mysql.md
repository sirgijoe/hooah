# FM-mysql

`use mysql` is a MySQL / MariaDB client written in pure Hooah (no native client library): it speaks the MySQL client/server protocol over `net.Net` and uses the `tls` plugin for encryption. It needs `net` and `rand` (both come from `main`: `sys.net`, `sys.random`; tests use `net.fake()` and `rand.fake(seed)`) and requires `tls 0.1.0`. One connection is a `mysql.Db`, a plain value holding the socket, optional `tls.Conn`, and settings, with no buffered bytes left between calls; every command starts with packet sequence id `0`. Every network call takes `net.Net` (`sys.net`) first.

- **Types:**
  - `TlsMode`: `MyTlsOff`, `MyTlsPrefer`, `MyTlsRequire` (default).
  - `Options`: connection settings (`user Text`, `database Text`, `password Text`, `tls_mode TlsMode`, `roots Bytes`, `insecure Bool`, `timeout_ms Int`, `max_message Int`, `max_rows Int`).
  - `Fault`: server `ERR_Packet` fields (`code Int`, `sqlstate Text`, `message Text`; `sqlstate` is `""` when absent).
  - `Error`:
    - `MyServer(fault Fault)` — server returned an `ERR_Packet` (leaves the connection usable; all other errors abort the connection).
    - `MyAuth(why Text)` — client-side authentication failure (unsupported auth plugin, or `caching_sha2_password` full authentication / `mysql_clear_password` requested over an unencrypted connection).
    - `MyTls(why Text)` — server does not support TLS when `MyTlsRequire` is set, TLS handshake failed, or certificate/hostname verification failed.
    - `MyNet(why Text)` — TCP address, connect, or socket I/O failure.
    - `MyTimeout(why Text)` — server did not answer within `timeout_ms`.
    - `MyClosed(why Text)` — peer closed the connection or socket is closed.
    - `MyProtocol(why Text)` — malformed packet, sequence id mismatch, `LOCAL INFILE` (`0xFB`) request, or unexpected packet header.
    - `MyBadValue(why Text)` — invalid UTF-8, unparseable number, NaN/Infinity float, or unsigned 64-bit integer above `Int` max.
    - `MyTooBig(why Text)` — packet payload exceeded `max_message`, column count exceeded `10000`, or result rows exceeded `max_rows`.
    - `MyMisuse(why Text)` — invalid caller argument (empty `host`, empty `user`, or wrong parameter count for a prepared statement).
  - `Value`: `MyNull`, `MyInt(n Int)`, `MyFloat(x Float)`, `MyBool(b Bool)`, `MyText(s Text)`, `MyBytes(b Bytes)`.
  - `Row`: `columns [Text]`, `values [Value]`.
  - `Reply`: `affected Int`, `last_insert_id Int`, `warnings Int`, `columns [Text]`, `types [Int]`, `rows [Row]`.
  - `Table`: `columns [Text]`, `rows [[Value]]`.
  - `TxState`: `MyTxIdle`, `MyTxOpen`.
  - `Stmt`: prepared statement handle (`id Int`, `num_params Int`, `num_columns Int`).
  - `Db`: connection handle (`sock Int`, `conn tls.Conn?`, `host Text`, `user Text`, `database Text`, `timeout_ms Int`, `max_message Int`, `max_rows Int`, `server_version Text`, `connection_id Int`, `server_caps Int`).

- **Options & Defaults:**
  - `options(user Text, database Text) Options` — defaults: `password ""`, `tls_mode MyTlsRequire`, `roots tls.default_options().roots` (bundled Mozilla roots), `insecure false`, `timeout_ms 30000` (30 s per wait), `max_message 67108864` (64 MB), `max_rows 5000000`.
  - `with_password(o Options, password Text) Options` — sets the login password.
  - `with_tls(o Options, mode TlsMode) Options` — sets `MyTlsOff`, `MyTlsPrefer`, or `MyTlsRequire`.
  - `with_roots(o Options, pem Bytes) Options` — trusts `pem` certificates instead of the bundled Mozilla roots.
  - `insecure_for_tests(o Options) Options` — disables certificate and hostname checks while still encrypting (for throwaway test servers only).
  - `with_timeout(o Options, ms Int) Options` — per-wait timeout in ms (`0` or less becomes `-1`, no limit).
  - `with_limits(o Options, max_message Int, max_rows Int) Options` — caps reassembled packet payload size (bytes) and result row count.

- **Connect, TLS & Login:**
  - `connect(n net.Net, rng rand.Source, host Text, port Int, o Options) Db fails Error` — connects TCP, reads Initial Handshake v10, upgrades TLS if enabled, sends HandshakeResponse41 (`PROTOCOL_41`, `SECURE_CONNECTION`, `PLUGIN_AUTH`, `TRANSACTIONS`, `CONNECT_WITH_DB` when `database != ""`, `utf8mb4` collation `45`; `MULTI_STATEMENTS`, `MULTI_RESULTS`, and `LOCAL_FILES` off), and completes `mysql_native_password`, `caching_sha2_password` (fast-auth, or full-auth **only** over TLS), or `AuthSwitchRequest`.
  - `close(n net.Net, db Db)` — sends `COM_QUIT` and closes the socket/TLS session; never fails; call at most once per connection.
  - `new_db(sock Int, host Text, o Options) Db` — wraps an already-connected socket before handshake (for tests/stepwise setup).
  - `start_tls(db Db, o Options) Db fails Error` — attaches a `tls.Conn` client session to `db` without running the handshake yet.
  - `tls_step(n net.Net, db Db, ms Int) Bool fails Error` — advances the TLS handshake once (`ms` 0 = non-blocking); returns `true` when done.
  - `finish_tls(n net.Net, db Db) Db fails Error` — loops `tls_step` until the TLS handshake finishes.
  - `attach(n net.Net, rng rand.Source, sock Int, host Text, o Options) Db fails Error` — runs Handshake v10, TLS upgrade, and login on an already-connected socket; closes the socket on failure.

- **Statements, Commands & Transactions:**
  - `run(n net.Net, db Db, sql Text, params [Value]) Reply fails Error` — prepares with `COM_STMT_PREPARE`, executes with `COM_STMT_EXECUTE` (binary protocol), and closes with `COM_STMT_CLOSE`.
  - `exec(n net.Net, db Db, sql Text, params [Value]) Int fails Error` — calls `run` and returns `affected`.
  - `query(n net.Net, db Db, sql Text, params [Value]) [Row] fails Error` — calls `run` and returns `rows`.
  - `query_one(n net.Net, db Db, sql Text, params [Value]) Row? fails Error` — calls `run` and returns the first row or `Absent`.
  - `query_table(n net.Net, db Db, sql Text, params [Value]) Table fails Error` — calls `run` and returns `Table(columns, [[Value]])`.
  - `prepare(n net.Net, db Db, sql Text) Stmt fails Error` — prepares a statement (`COM_STMT_PREPARE`) for repeated execution.
  - `execute(n net.Net, db Db, stmt Stmt, params [Value]) Reply fails Error` — executes a prepared `Stmt` (`COM_STMT_EXECUTE`, binary protocol).
  - `close_stmt(n net.Net, db Db, stmt Stmt)` — sends `COM_STMT_CLOSE` (no server reply; never fails).
  - `script(n net.Net, db Db, sql Text) Reply fails Error` — executes a single SQL statement via `COM_QUERY` (text protocol, no parameters).
  - `ping(n net.Net, db Db) Nothing fails Error` — sends `COM_PING` and checks `OK`.
  - `use_db(n net.Net, db Db, database Text) Nothing fails Error` — switches the default schema via `COM_INIT_DB`.
  - `begin(n net.Net, db Db) Nothing fails Error` — runs `START TRANSACTION`.
  - `commit(n net.Net, db Db) Nothing fails Error` — runs `COMMIT`.
  - `rollback(n net.Net, db Db) Nothing fails Error` — runs `ROLLBACK`.
  - `state(n net.Net, db Db) TxState fails Error` — sends `COM_PING` and inspects `status_flags` (`MyTxOpen` when in a transaction, else `MyTxIdle`).

- **Values, Rows, Errors & Hex:**
  - `as_int(v Value) Int?`, `as_float(v Value) Float?` (also widens `MyInt`), `as_bool(v Value) Bool?` (also maps `MyInt(0)` -> `false`, `MyInt(1)` -> `true`), `as_text(v Value) Text?`, `as_bytes(v Value) Bytes?`, `is_null(v Value) Bool`.
  - `value(row Row, name Text) Value?`, `at(row Row, i Int) Value?`, `get_int(row Row, name Text) Int?`, `get_float(row Row, name Text) Float?`, `get_bool(row Row, name Text) Bool?`, `get_text(row Row, name Text) Text?`, `get_bytes(row Row, name Text) Bytes?`, `cell_is_null(row Row, name Text) Bool`.
  - `sqlstate(e Error) Text` (`""` for non-server errors), `error_code(e Error) Int` (`0` for non-server errors), `error_text(e Error) Text`, `is_constraint_violation(e Error) Bool` (SQLSTATE `23000` or codes `1062`, `1048`, `1451`, `1452`, `3819`, `4025`), `is_login_refused(e Error) Bool` (SQLSTATE `28000` or code `1045`).
  - `to_hex(b Bytes) Text`, `from_hex(t Text) Bytes?`.

- **Not supported:** connection pools, replication, X protocol, compression, `LOCAL INFILE` (refused with `MyProtocol`), `COM_STMT_SEND_LONG_DATA`, multi-statements, stored-procedure multi-results, query builders, OS certificate store (pass custom roots via `with_roots`).

- **Common mistakes:**
  - Putting quotes inside `f"..."` (e.g. `f"name={mysql.get_text(r, \"a\")}"` is a syntax error; bind the result to a variable first).
  - Passing `?` placeholders to `script(...)` (`script` uses text `COM_QUERY` with no parameters; use `query`/`exec`/`run` with `[Value]` parameters).
  - Using `Db` after a non-`MyServer` error (network, timeout, protocol, and TLS errors abort the socket; only `MyServer` leaves `Db` usable).
  - Using `caching_sha2_password` full authentication over `MyTlsOff` (the client refuses to send a cleartext password without TLS and returns `MyAuth`).
  - Calling `mysql.connect` without `sys.random` (unlike `redis`, `mysql.connect` takes `(n, rng, host, port, o)`).
  - Trying to `use mysql_auth` in application code (`mysql_auth` is internal to the `mysql` plugin; `use mysql` only).

### Examples

1. Connect and query one row:
```
use mysql

rule main(sys) fails Text
    o = mysql.with_password(mysql.options("app", "shop"), "secret")
    db = mysql.connect(sys.net, sys.random, "db.example.org", 3306, o).or_err("cannot connect")?
    r = mysql.query_one(sys.net, db, "SELECT id, name FROM items WHERE id = ?", [mysql.MyInt(7)]).or_err("query failed")?
    when r
        Absent => sys.print("not found")
        Hold(row) => sys.print(mysql.get_text(row, "name").or("(no name)"))
    end
    mysql.close(sys.net, db)
    Pass(Nothing)
end
```

2. Error handling:
```
use mysql

rule describe_err(e mysql.Error) Text
    when e
        mysql.MyServer(f) =>
            if mysql.is_constraint_violation(e)
                return f"constraint {f.code}: {f.message}"
            end
            if mysql.is_login_refused(e)
                return f"login refused ({f.code})"
            end
            mysql.error_text(e)
        _ => mysql.error_text(e)
    end
end

>> describe_err(mysql.MyServer(mysql.Fault(1062, "23000", "Duplicate entry"))) == "constraint 1062: Duplicate entry"
>> describe_err(mysql.MyServer(mysql.Fault(1045, "28000", "Access denied"))) == "login refused (1045)"
>> describe_err(mysql.MyAuth("caching_sha2_password full authentication requires TLS")) == "login failed: caching_sha2_password full authentication requires TLS"
```

3. Offline test with `net.fake()` and hand-built wire bytes:
```
use mysql

rule offline_query() Text
    n = net.fake()
    l = n.listen("my:3306").or(0)
    c = n.connect("my:3306", 0).or(0)
    s = n.accept(l, 0).or(0)
    hs = mysql.from_hex("4a0000000a382e302e3336002a00000031323334353637380009a22d0200080015000000000000000000006162636465666768696a6b6c006d7973716c5f6e61746976655f70617373776f726400").or(Bytes(""))
    ok = mysql.from_hex("0700000200000002000000").or(Bytes(""))
    _ = n.write(s, hs.concat(ok))
    o = mysql.with_tls(mysql.with_password(mysql.options("app", "shop"), "pw"), mysql.MyTlsOff)
    when mysql.attach(n, rand.fake(1), c, "my", o)
        Fail(e) => return mysql.error_text(e)
        Pass(db) =>
            rset = mysql.from_hex("01000001011e00000203646566047465737401740174016e016e0c2d00ff00000003000000000005000003fe0000020002000004013705000005fe00000200").or(Bytes(""))
            _ = n.write(s, rset)
            when mysql.script(n, db, "SELECT 7 AS n")
                Fail(e2) => return mysql.error_text(e2)
                Pass(rep) =>
                    mysql.close(n, db)
                    return f"n={mysql.get_int(rep.rows[0], rep.columns[0]).or(0)}"
            end
    end
end

>> offline_query() == "n=7"
```

4. TLS with custom certificate roots:
```
use mysql

rule main(sys) fails Text
    pem = sys.files.read_bytes("/etc/ssl/private-ca.pem").or_err("cannot read CA")?
    o = mysql.with_roots(mysql.with_password(mysql.options("app", "shop"), "secret"), pem)
    o = mysql.with_tls(o, mysql.MyTlsRequire)
    db = mysql.connect(sys.net, sys.random, "db.internal", 3306, o).or_err("tls connect failed")?
    mysql.ping(sys.net, db).or_err("ping failed")?
    mysql.close(sys.net, db)
    Pass(Nothing)
end
```

5. Prepared statement with parameters:
```
use mysql

rule find_user(n net.Net, db mysql.Db, min_age Int, role Text) [mysql.Row] fails mysql.Error
    params = [mysql.MyInt(min_age), mysql.MyText(role)]
    mysql.query(n, db, "SELECT id, name FROM users WHERE age >= ? AND role = ?", params)
end

rule main(sys) fails Text
    o = mysql.with_tls(mysql.with_password(mysql.options("app", "shop"), "pw"), mysql.MyTlsOff)
    db = mysql.connect(sys.net, sys.random, "127.0.0.1", 3306, o).or_err("connect failed")?
    rows = find_user(sys.net, db, 18, "admin").or_err("query failed")?
    sys.print(f"found {rows.len}")
    mysql.close(sys.net, db)
    Pass(Nothing)
end
```

6. Transaction with rollback on failure:
```
use mysql

rule transfer(n net.Net, db mysql.Db, from_id Int, to_id Int, cents Int) Nothing fails mysql.Error
    mysql.begin(n, db)?
    moved = mysql.exec(n, db, "UPDATE accounts SET cents = cents - ? WHERE id = ? AND cents >= ?", [mysql.MyInt(cents), mysql.MyInt(from_id), mysql.MyInt(cents)])
    when moved
        Fail(e) =>
            mysql.rollback(n, db)?
            return Fail(e)
        Pass(rows) =>
            if rows != 1
                mysql.rollback(n, db)?
                return Pass(Nothing)
            end
    end
    _ = mysql.exec(n, db, "UPDATE accounts SET cents = cents + ? WHERE id = ?", [mysql.MyInt(cents), mysql.MyInt(to_id)])?
    mysql.commit(n, db)
end

rule main(sys) fails Text
    o = mysql.with_tls(mysql.with_password(mysql.options("app", "shop"), "pw"), mysql.MyTlsOff)
    db = mysql.connect(sys.net, sys.random, "127.0.0.1", 3306, o).or_err("connect failed")?
    transfer(sys.net, db, 1, 2, 500).or_err("transfer failed")?
    mysql.close(sys.net, db)
    Pass(Nothing)
end
```
