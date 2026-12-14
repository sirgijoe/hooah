# FM-postgres

`use postgres` is a PostgreSQL client written in Hooah (no client library): the frontend/backend protocol 3.0 over `net.Net`, and the `tls` plugin for encryption. It needs `net` and `rand` (both come from `main`: `sys.net`, `sys.random`; tests use `net.fake()` and `rand.fake(seed)`) and uses the `tls` plugin (`requires`). One connection is a `postgres.Db`, a plain value that holds the socket and the settings and never buffered bytes: every call sends its request and reads the whole answer up to ReadyForQuery, so copies of a `Db` are the same connection. Every call takes the `net.Net` (`sys.net`) first, like `tls` and `httpd`.

- **Connect:** `postgres.connect(n, rng, host, port, o)` -> `Db fails postgres.Error` (`rng` is `sys.random`, used for the SCRAM nonce); `postgres.close(n, db)` (sends Terminate, closes; never fails; once per connection). `o = postgres.options(user, database)` (`database` "" = the user's name), then `with_password(o, pw)`, `with_tls(o, mode)`, `with_roots(o, pem Bytes)`, `with_timeout(o, ms)`, `with_application(o, name)`, `with_limits(o, max_message, max_rows)`, `insecure_for_tests(o)`. **TLS defaults to `TlsRequire`**: the server must offer TLS and its certificate must verify against `o.roots` (the bundled Mozilla set of the `tls` plugin unless `with_roots`) and match the host name given to `connect`; `TlsPrefer` encrypts and verifies when the server offers TLS but goes on in plain text when it says no (a middle man can make it say no); `TlsOff` never asks (use it for a local server without TLS). The wait for the server is `timeout_ms` per network wait (default 30000; 0 or less = no limit), not a limit on a whole call; message limit 64 MB, result limit 5,000,000 rows (`PgTooBig` past either).
- **Login:** trust, cleartext password, md5 and SCRAM-SHA-256 (no channel binding, so not `SCRAM-SHA-256-PLUS`), chosen by what the server asks for; Kerberos, GSS and SSPI are `PgAuth`. md5 is implemented in Hooah (core `hash` has none); SCRAM uses `hash.hmac_sha256_raw` (PBKDF2 in Hooah; the iteration count a server asks for is capped at 1,000,000). The password is used as UTF-8 text as given (no SASLprep: a password with characters that SASLprep changes may fail against SCRAM). A server that skips SCRAM verification or sends the wrong signature is refused (`PgAuth`).
- **Statements:** `postgres.run(n, db, sql, params)` -> `Reply fails Error` (one statement, `$1 $2 ...` marks, extended protocol Parse/Bind/Describe/Execute/Sync with the unnamed statement; a second statement in `sql` is the server's error 42601); `exec(...)` -> Int (rows changed, from the command tag; 0 for CREATE and the like); `query(...)` -> `[Row]`; `query_one(...)` -> `Row?` (Absent for no rows); `query_table(...)` -> `Table` (`.columns [Text]`, `.rows [[Value]]`); `script(n, db, sql)` -> `[Reply]` (many statements in one text through the simple protocol, no parameters, one `Reply` per statement; the server runs them as one implicit transaction, so an error in one undoes all of them). `Reply` is `tag` ("SELECT 3", "INSERT 0 1"), `columns`, `types` (type numbers), `rows`, `affected`, `notices [Fault]` (NoticeResponse messages for that statement: RAISE NOTICE and the like; they never fail a call). Transactions: `begin(n, db)`, `commit`, `rollback`, and `state(n, db)` -> `TxIdle` / `TxOpen` / `TxFailed` (one round trip with an empty query); there is no closure-taking helper, so write `begin`, your statements, then `commit` or `rollback` yourself; after a `PgServer` error inside a transaction run `rollback`.
- **Values:** parameters and cells are `postgres.Value`: `PgNull`, `PgInt(n)`, `PgFloat(x)`, `PgBool(b)`, `PgText(s)`, `PgBytes(b)`. Results are read in text format and typed by the column's type number: int2, int4, int8, oid -> `PgInt`; float4, float8 -> `PgFloat` (NaN and Infinity cannot be a Hooah `Float`: `PgBadValue`); bool -> `PgBool`; bytea -> `PgBytes` (hex form, the server default); **everything else, including numeric, dates, timestamps, uuid, json and arrays, is `PgText` with the server's own text form** (parse it yourself or cast in SQL: `x::int`, `to_char`). Parameters are sent in text form and declared by their case: `PgInt` as int8, `PgFloat` as float8, `PgBool` as bool, `PgBytes` as bytea, `PgText` and `PgNull` with no declared type (the server infers it from the SQL, so `$1::int` or a column comparison works; a bare `SELECT $1` is text). Values only ever go in as parameters, never pasted into the SQL text. `postgres.to_hex(b)` / `postgres.from_hex(t)` convert Bytes and hex text.
- **Rows:** `Row` has `columns [Text]` and `values [Value]`. `get_int(row, name)` -> `Int?`, `get_float` (also reads a `PgInt`), `get_bool`, `get_text`, `get_bytes`, `value(row, name)` -> `Value?`, `at(row, i)` -> `Value?`, `cell_is_null(row, name)` -> Bool; the `get_*` rules give `Absent` for NULL, for a missing column and for a cell of another type, so `get_text(r, "note").or("")` reads a nullable column. With two columns of one name the first wins. `as_int(v)`, `as_float`, `as_bool`, `as_text`, `as_bytes`, `is_null(v)` do the same on one `Value`.
- **Errors:** `postgres.Error` is `PgServer(fault)` (the server's ErrorResponse: `fault.code` is the SQLSTATE "23505", `.message`, `.severity`, `.detail`, `.hint`, `.position`, `.context`, `.schema_name`, `.table_name`, `.column_name`, `.datatype_name`, `.constraint_name`), `PgAuth(why)`, `PgTls(why)` (refused, handshake failed, certificate not accepted), `PgNet(why)` (bad address, refused, no route), `PgTimeout(why)`, `PgClosed(why)`, `PgProtocol(why)` (the server sent something that is not the protocol), `PgBadValue(why)`, `PgTooBig(why)`, `PgMisuse(why)`; `?` needs `fails postgres.Error`. Helpers: `sqlstate(e)` ("" for non-server errors), `error_text(e)`, `is_constraint_violation(e)` (23502, 23503, 23505, 23514), `is_login_refused(e)` (28000, 28P01). **A `PgServer` error leaves the connection usable; every other error closes it** (the stream may be in an unknown place) and the `Db` must not be used again (a second call fails with `PgClosed`; do not call `close` on it). A FATAL or PANIC error from the server (a terminated backend) is `PgServer` and also ends the connection.
- **Variant names** all start with `Pg` (and `Tls`, `Tx`) because two used modules may not share a variant name (`sqlite` and `tls` already have `Closed`, `Io`, `Timeout`).
- **Not supported:** COPY (`COPY ... FROM STDIN` and `TO STDOUT` fail with SQLSTATE 0A000 and the connection stays usable), LISTEN/NOTIFY messages (dropped), binary format, named prepared statements kept between calls, cancel requests, Kerberos/GSS/SSPI, SCRAM channel binding, SASLprep, unix sockets, replication, TLS client certificates, and a TLS mode that skips the host name check (the host name is always checked unless `insecure_for_tests`). The operating system's certificate store is not read (the `tls` plugin's rule): pass your own PEM with `with_roots` for a private CA. The `Db` keeps no state between calls, so a query that makes the server send LISTEN notifications loses them.
- **Step by step (for tests and tools):** `new_db(sock, host, o)` makes a `Db` on a socket that is already connected; `attach(n, rng, sock, host, o)` does TLS and login on it; its parts are `negotiate_tls(n, db, o)` (SSLRequest, then the TLS session without the handshake), `tls_step(n, db, ms)` -> Bool (one step of the handshake, `ms` 0 = never wait; `finish_tls` loops it), and `login(n, rng, db, o)`. On `net.fake()` a test plays the server end by writing recorded bytes to it before the call (`plugins/postgres/tests/all.hua` replays real conversations this way). `md5_login_text(user, password, salt)` is the md5 answer.
- **Limits:** the TLS upgrade takes its client session from the `tls` plugin through a private `net.fake()` and puts it on the connection's socket (the `tls` plugin has no "upgrade this socket" call yet; this relies on the public `tls.Conn` fields); Windows and macOS are UNTESTED-WIN / UNTESTED-MAC (the code is plain Hooah over `net`; `net` itself is untested there); a result is held in memory (5,000,000 rows by default; a 100,000 row result of five columns reads in about one second); a connection is not shared between programs.

```
use postgres

rule main(sys) fails Text
    o = postgres.with_password(postgres.options("app", "shop"), "secret")
    db = postgres.connect(sys.net, sys.random, "db.example.org", 5432, o).or_err("cannot connect")?
    r = postgres.query_one(sys.net, db, "SELECT id, name FROM customers WHERE id = $1", [postgres.PgInt(7)]).or_err("query failed")?
    if r.is_absent
        sys.print("no such customer")
    else
        row = r.or(postgres.Row([], []))
        sys.print(postgres.get_text(row, "name").or("(no name)"))
    end
    postgres.close(sys.net, db)
end
```

```
use postgres

rule transfer(n net.Net, db postgres.Db, from_id Int, to_id Int, cents Int) Nothing fails postgres.Error
    postgres.begin(n, db)?
    moved = postgres.exec(n, db, "UPDATE accounts SET cents = cents - $1 WHERE id = $2 AND cents >= $1", [postgres.PgInt(cents), postgres.PgInt(from_id)])
    when moved
        Fail(e) =>
            postgres.rollback(n, db)?
            return Fail(e)
        Pass(rows) =>
            if rows != 1
                postgres.rollback(n, db)?
                return Pass(Nothing)
            end
    end
    _ = postgres.exec(n, db, "UPDATE accounts SET cents = cents + $1 WHERE id = $2", [postgres.PgInt(cents), postgres.PgInt(to_id)])?
    postgres.commit(n, db)
end
```
