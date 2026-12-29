# FM-tar

`use tar` reads and writes tar archives (ustar, pax and GNU long names), pure Hooah. For `.tar.gz` add `gzip`.

- `tar.extract(files, archive, dir)` -> `tar.Report fails tar.Error`: takes the archive file apart below `dir` (made when missing). `.files Int`, `.folders Int`, `.skipped [Text]` (links and devices: they are named, never made). `files` is `sys.files`.
- `tar.extract_bytes(files, archive Bytes, dir)` -> `Report fails Error`: the same for an archive in memory: `tar.extract_bytes(files, gzip.unpack(files.read_bytes("x.tar.gz")?, max)?, dir)` (`max`: the largest unpacked size you accept).
- Safe with an archive from a stranger: every name is checked before the first file is written, and one that leads out (`/x`, `C:x`, a `..` part, a backslash) is `TarUnsafe(name)`, with nothing written. Nothing is replaced: a file that is there is `TarIo` (what was written before it stays). A name that is in the archive twice counts once, the later one.
- `tar.list(files, archive)` -> `[tar.Info] fails Error`: `.name`, `.kind`, `.size`, `.mode`, `.mtime` (seconds since 1970), `.link`; reads only the headers.
- `tar.unpack(archive Bytes)` -> `[tar.Entry] fails Error`: `.name`, `.kind`, `.data Bytes`, `.mode`, `.mtime`, `.link`. The names are as the archive has them: give one to `tar.safe_name(name)` -> `Text fails Error` before you use it as a path.
- `tar.pack_folder(files, dir)` -> `tar.Packed fails Error`: `.bytes` is the archive of everything below `dir`, `.skipped` the links, which are not followed. Then `files.write_bytes("x.tar", p.bytes)`, or `gzip.pack(p.bytes)` for `.tar.gz`.
- `tar.pack([Entry])` -> `Bytes fails Error`: `tar.file(name, bytes)`, `tar.folder(name)`, or a whole `tar.Entry(name, tar.TarSymLink, Bytes(""), 511, 0, "target")`. The same entries give the same bytes.
- `tar.Kind`: `TarFile`, `TarFolder`, `TarSymLink`, `TarHardLink`, `TarOther`. `mode` is the number of the permissions: 420 is rw-r--r--, 493 rwxr-xr-x.
- `Error`: `TarBad(why)` (damaged, cut short, or no tar archive), `TarUnsafe(name)`, `TarIo(why)`, `TarMisuse(why)`; `tar.error_text(e)` -> `Text`.
- Limits: a new archive and each single file are held in memory (`extract` reads the archive itself in pieces). Permissions cannot be read, so `pack_folder` writes files as 420; `extract` sets only "runnable" (Linux, macOS), no other permission, owner or time. Sparse files are refused. The `tar.exe` of Windows cannot read names outside its code page, whoever wrote them; the `tar` of macOS unpacks `ü` as `u` and a combining mark (`tar.extract` keeps each name as the archive has it).

```
use tar

rule names(archive Bytes) [Text] fails tar.Error
    Pass(tar.unpack(archive)?.map(e => e.name))
end

rule both() [Text] fails tar.Error
    names(tar.pack([tar.folder("docs"), tar.file("docs/a.txt", Bytes("hello"))])?)
end

rule main(sys) fails Text
    when tar.extract(sys.files, sys.args[0], "out")
        Pass(r) => sys.print(f"{r.files} files, not made: {r.skipped}")
        Fail(e) => return Fail(tar.error_text(e))
    end
    Pass(Nothing)
end

>> both() == Pass(["docs/", "docs/a.txt"])
```
