# FM-sqlite

`use sqlite` is the SQLite database engine (a native plugin: C vendored in the plugin, built into the program by one `hua build`; `sqlite.version()` -> `"3.55.0"`). Every value goes in as a bound parameter; there is no way to build SQL from values. A database is a `sqlite.Db` (copies are the same database; it closes with its last copy or at `close`).

- `sqlite.Value` is one cell or parameter: `Null`, `Integer(n Int)`, `Real(x Float)`, `Str(s Text)`, `Blob(b Bytes)`. Helpers: `as_int(v)` -> `Int?`, `as_float(v)` -> `Float?` (also an Integer), `as_text(v)` -> `Text?`, `as_bytes(v)` -> `Bytes?`, `is_null(v)` -> `Bool`. A `Real` that is NaN or infinite cannot be stored or read (`BadValue`); a `Str` read back must be valid text without NUL (`BadText`; read `CAST(c AS BLOB)` instead).
- `sqlite.open(files, path)` -> `Db fails Error`: `files` is `fs.Files` (create and write) or `files.read_only(dir)` (every write is `ReadOnly`); `path` is checked against the folder of `files`, outside it is `Denied`; a fake file system is `NoFiles`. `sqlite.memory()` -> `Db fails Error` is the fake: a real private in-memory database, same engine and rules. `sqlite.close(db)` -> `Nothing fails sqlite.Error` (write `sqlite.close(db)?`; twice is fine; any other use afterwards is `Closed`), `is_open(db)`, `timeout(db, ms)` (wait for another program's lock; default 0 = `Busy` at once).
- `exec(db, sql, params)` -> `Int fails Error` (rows changed; 0 for a SELECT or a CREATE). `query(db, sql, params)` -> `[{Text: Value}] fails Error` (column name to value; two columns of one name: the later wins), `query_one(...)` -> `{Text: Value}? fails Error`, `query_table(...)` -> `Table fails Error` (`.columns [Text]`, `.rows [[Value]]`). `script(db, sql)` -> `Nothing fails Error` runs many statements with no parameters.
- `params [Value]` fill the `?` marks (`?1`, `:name` too) in order of first appearance; a different count is `Misuse`. `sql` must be exactly one statement (`;` and comments after it are fine): a second statement is `Misuse`, so `"...; DROP TABLE t"` never runs. ATTACH of a file (the name as text, `?` or an expression) and `VACUUM INTO` are `Denied`; loading extensions does not exist; foreign keys are on.
- `last_insert_id(db)` -> `Int fails Error`. Transactions: `begin(db)` (takes the write lock at once), `commit(db)`, `rollback(db)`, `in_transaction(db)` -> `Bool fails Error`; a failed statement inside one does not end it (decide: commit or roll back); `SAVEPOINT` through `exec` works.
- `sqlite.Error`: `Sql(why)` (bad SQL, no such table), `Constraint(code, why)` (code 2067 UNIQUE, 1555 PRIMARY KEY, 1299 NOT NULL, 787 FOREIGN KEY, 275 CHECK, 3091 STRICT type), `Busy`, `ReadOnly`, `Corrupt` (also not a database), `Full`, `Io` (cannot open), `Closed`, `Misuse`, `BadValue`, `BadText`, `Denied`, `NoFiles`, `Other(code, why)`; each but `Closed` carries `why`. `?` needs `fails sqlite.Error`.
- SQLite keeps its own rules: column affinity (`'42'` in an INTEGER column becomes 42), `7 / 2` is 3, integer overflow turns to a Real, text sorts by bytes, `upper` and `LIKE` fold ASCII only.

```
use sqlite

rule add_note(db sqlite.Db, text Text) Int fails sqlite.Error
    _ = sqlite.exec(db, "INSERT INTO notes(body) VALUES (?)", [sqlite.Str(text)])?
    sqlite.last_insert_id(db)
end

rule main(sys) fails sqlite.Error
    db = sqlite.open(sys.files, "notes.db")?
    sqlite.script(db, "CREATE TABLE IF NOT EXISTS notes(id INTEGER PRIMARY KEY, body TEXT NOT NULL)")?
    id = add_note(db, "buy clay")?
    rows = sqlite.query(db, "SELECT id, body FROM notes WHERE id <= ? ORDER BY id", [sqlite.Integer(id)])?
    each r from rows
        sys.print(sqlite.as_text(r["body"]).or("?"))
    end
    sqlite.close(db)?
end
```
