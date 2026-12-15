# mysql plugin notes

## Admission check (`docs/ADMISSION.md`)
- **Passes admission:** A MySQL/MariaDB client cannot be built from existing core features without a dedicated wire-protocol implementation; it takes `net.Net` and `rand.Source` capabilities explicitly, uses `tls` for encryption, works offline over `net.fake()` with hand-built protocol fixtures, and has a typed `mysql.Error` and `mysql.Value` API mirroring `postgres`.

## Design & assumptions
- **Variant names:** Prefixed with `My` (`MyTlsOff`/`MyTlsPrefer`/`MyTlsRequire`, `MyServer`..`MyMisuse`, `MyNull`..`MyBytes`, `MyTxIdle`/`MyTxOpen`) so programs can `use mysql` alongside `postgres`, `sqlite`, or `tls` without variant-name collisions.
- **Character set:** HandshakeResponse41 uses collation id `45` (`utf8mb4_general_ci`) for universal compatibility across MySQL 5.7, MySQL 8.0, and MariaDB.
- **Prepared statements & `run`:** `run`/`query`/`query_one`/`query_table`/`exec` prepare with `COM_STMT_PREPARE`, execute with `COM_STMT_EXECUTE` (binary protocol), and close with `COM_STMT_CLOSE`. `script` uses `COM_QUERY` (text protocol, no parameters).
- **`CLIENT_DEPRECATE_EOF`:** Left off so `ColumnDefinition` and result-set rows always terminate with an explicit `EOF` packet (`0xFE`, length < 9).
- **`files` in `plugin.json`:** Left with placeholder hashes as instructed (`hua pin` is not run).
