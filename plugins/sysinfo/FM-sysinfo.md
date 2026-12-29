# FM-sysinfo

`use sysinfo` tells about the computer the program runs on. It changes nothing, starts no program and opens no connection.

- `sysinfo.read(files, path)` -> `sysinfo.Info fails sysinfo.Error`: all facts at once. `files` is `sys.files` (or `fs.Read`, or `files.within(dir)`), `path` a file or folder on the disk you mean; `"."` for the current one.
- `Info`: `.os` (`"windows"`, `"linux"`, `"macos"`), `.version` (`"11 25H2 (build 26200)"`, `"Ubuntu 26.04 LTS"`, `"26.1"`), `.arch` (`"x86_64"`, `"arm64"`), `.cpus` (processors the program can use, at least 1), `.memory` and `.memory_free`, `.disk` and `.disk_free` (Int, bytes), `.host`, `.cores` (`Int?`; two `cpus` are often one core), `.gpus` (`[sysinfo.Gpu]?`).
- `sysinfo.Gpu`: `.name Text`, `.memory Int?` (bytes of its own video memory). `.gpus` is `Hold([])` when there is no graphics card. `Absent`, for `.gpus` or `.memory`, means the system does not tell; it is never a guess, so ask the user then:
  - Windows: names and memory of all cards (DXGI). For one that is part of the processor, `.memory` is only the small part set aside for it.
  - Linux: names (the PCI list, the NVIDIA driver; `PCI device 10de:2786` when neither has it). Memory only for AMD: NVIDIA and Intel tell it only through libraries of their own. With an NVIDIA driver, `nvidia-smi --query-gpu=memory.total --format=csv,noheader,nounits` (in MiB, through `proc`) does. In WSL and Hyper-V `.gpus` is `Absent`.
  - macOS: on Apple's own processors one card with the name of the processor, `.memory` `Absent`: it uses the main memory (`.memory`, `.memory_free` of `Info`). On Intel Macs `.gpus` is `Absent`.
- The video memory that is free is not there.
- Any other fact the system does not tell is `""` or `0`. `.memory_free` is what programs can still get, `.disk_free` what this user can still write; both change all the time.
- `sysinfo.size_text(bytes)` -> `Text`: `"8.0 GB"` (1024 to a KB).
- `Error`: `SysNoPath(path)`, `SysDenied(path)` (also a path outside `files.within(..)`), `SysFailed(why)`; `sysinfo.error_text(e)` -> `Text`.
- Tests: with `fs.fake(..)` or `fs.fake_read(..)`, `read` gives `sysinfo.fake()`, the same made-up computer everywhere. For another one, let the rule under test take an `Info`: `i = sysinfo.fake()`, then `i.memory_free = 0`, `i.cores = Absent`, `i.gpus = Hold([sysinfo.Gpu("Small", Hold(4294967296))])`.
- Only the name of the system: `sys.os()` is built in and needs no plugin.

```
use sysinfo

rule room(i sysinfo.Info, need Int) Text
    if i.disk_free < need
        return f"only {sysinfo.size_text(i.disk_free)} left on {i.host}"
    end
    "enough room"
end

rule check(files fs.Read, need Int) Text
    when sysinfo.read(files, ".")
        Pass(i) => room(i, need)
        Fail(e) => sysinfo.error_text(e)
    end
end

rule main(sys)
    sys.print(check(sys.files, 1000000000))
end

>> check(fs.fake({"a": ""}), 1000) == "enough room"
>> check(fs.fake({"a": ""}), 100000000000) == "only 50.0 GB left on fake-host"
```
