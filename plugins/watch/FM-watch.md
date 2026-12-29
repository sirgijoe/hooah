# FM-watch

`use watch` tells what is created, changed, renamed and deleted in a folder and in everything below it (Windows, Linux, macOS).

- `watch.open(files, dir)` -> `watch.Watcher fails watch.Error`: `files` is `sys.files`, or a limited one (`files.within(d)`, `files.read_only(d)`; the watcher then never looks outside). What happens from here on is reported, also between two calls of `wait`.
- `watch.wait(w, ms)` -> `[watch.Event] fails Error`: the events since the last call; when there are none it waits for the first, up to `ms` (`0`: do not wait, `-1`: no limit). An empty list: nothing happened (on Linux also when a signal such as Ctrl-C came).
- `watch.Event`: `Created(path)`, `Changed(path)` (the contents of a file), `Renamed(old, path)` (also into another folder), `Deleted(path)`. Paths are below the watched folder with `/` between the names on every system (`path.join(dir, p)` is the file). `watch.path_of(e)` -> `Text` is the path (of a rename the new one).
- A new folder gives a `Created` for itself and for each thing in it; a deleted one a `Deleted` for each. A renamed one gives one `Renamed` for the folder and nothing for its contents: change the start of the paths you keep.
- What happens in a short time is put together: many writes are one `Changed`, a file made and deleted at once is nothing, a save through a temporary file (`write` + `replace`) is one `Changed`, a file moved out of the folder is `Deleted`. The list can be followed from first to last, but it is not in the order of time. A program that writes slowly gives several `Changed`: read the file when it has been quiet for a while.
- `watch.fake()` -> `Watcher` for `>>` examples: `watch.push(w, [events])` puts in what one later `wait` gives; with none left `wait` gives `[]` at once. `watch.open(fs.fake(..), d)` gives a fake too.
- `Error`: `WatchNoFolder(why)`, `WatchDenied(why)`, `WatchGone(why)` (the watched folder was deleted; open a new watcher), `WatchLimit(why)` (Linux: too many folders for `fs.inotify.max_user_watches`; everywhere: more than 2 million entries), `WatchFailed(code, why)`; `watch.error_text(e)` -> `Text`.
- The watcher ends when the last copy of it is gone; there is no `close`. Links (also Windows junctions) are entries, not followed. Rights and owners are not reported. Windows reports a file that another program keeps open and writes to only when it is closed or flushed. A network disk may report nothing.
- `wait` blocks the program: in a program with a window call `wait(w, 0)` on each `tick`.

```
use watch

// waits for the next saved .txt file; Absent when none comes in time
rule next_text(w watch.Watcher, ms Int) Text? fails watch.Error
    each e from watch.wait(w, ms)?
        p = watch.path_of(e)
        when e
            watch.Deleted(_) => Nothing
            _ =>
                if p.ends_with(".txt")
                    return Pass(Hold(p))
                end
        end
    end
    Pass(Absent)
end

rule faked() Text? fails watch.Error
    w = watch.fake()
    watch.push(w, [watch.Deleted("a.txt"), watch.Created("b/c.txt")])
    next_text(w, 1000)
end

rule main(sys) fails Text
    w = watch.open(sys.files, ".").or_err("cannot watch this folder")?
    sys.print(f"{next_text(w, 60000).or(Absent)}")
    Pass(Nothing)
end

>> faked() == Pass(Hold("b/c.txt"))
```
