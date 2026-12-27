# FM-secrets

`use secrets` keeps a password or key in the operating system's own secret store: Windows Credential Manager, the macOS keychain, the Linux Secret Service (GNOME Keyring, KWallet).

- `secrets.open(files)` -> `secrets.Store fails secrets.Error`. `files` is `sys.files`: the store belongs to the user, like the whole disk, so a fake, a `files.within(dir)` and an `fs.Read` do not open it. A helper takes `st secrets.Store`.
- `secrets.fake()` -> `secrets.Store`: empty, in memory, the same limits and errors. Use it in `>>` examples.
- `secrets.set(st, service, account, value Bytes)` and `secrets.set_text(st, service, account, value Text)` -> `Nothing fails Error`: stores it, in place of the one that is there.
- `secrets.get(st, service, account)` -> `Bytes? fails Error`, `secrets.get_text(..)` -> `Text? fails Error`: `Absent` when nothing is stored (an empty value is not `Absent`).
- `secrets.delete(st, service, account)` -> `Bool fails Error`: true when there was one.
- `service` is your program's name, `account` whose secret it is; both are exact to the case. Limits, the same on every system: each name 1 to 255 bytes (`secrets.MAX_NAME`), a value 0 to 2560 bytes (`secrets.MAX_VALUE`).
- `Error`: `NotAvailable(why)` (no store here: Linux without libsecret 0.19 or without a running service, a Windows network sign-in, a Mac user without a keychain), `Refused(why)` (locked, or the user said no), `NeedsFullFiles(why)` (`open` got a fake or one folder), `BadSecret(why)` (a name or value outside the limits, or `get_text` on bytes that are not text), `StoreFailed(code, why)`. A secret is never written to a file instead: on `NotAvailable` ask the user, or read an environment variable.
- A program sees only what Hooah programs stored (the stored name starts `hooah:`), not the credentials of others. Every program of the same user can ask for them.
- A call can wait for the user (a window that asks to unlock the store). On a Mac the keychain asks again after the program was rebuilt.
- Do not print a secret: `Text(b)` and f-strings show all of it. The program's own memory holds the value while it is in use.

```
use secrets

rule token(st secrets.Store) Text fails secrets.Error
    Pass(secrets.get_text(st, "my-app", "api")?.or("none"))
end

rule main(sys) fails Text
    st = secrets.open(sys.files).or_err("no secret store")?
    secrets.set_text(st, "my-app", "api", "s3cret").or_err("not stored")?
    sys.print(f"{token(st).or("").len} characters stored")
    Pass(Nothing)
end

>> token(secrets.fake()) == Pass("none")
```
