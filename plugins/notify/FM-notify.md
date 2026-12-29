# FM-notify

`use notify` shows a short message on the desktop, with what the system brings along. Pure Hooah over `proc.Runner`.

- `notify.open(sys.proc, sys.os(), app)` -> `notify.Notifier`; `app` is the name of your program (`""` for none).
- `notify.show(n, title, body)` -> `Nothing fails notify.Error`: hands the message to the system and does not wait until it is seen. `title` 1 to 200 characters, `body` up to 2000 (the system shows less, often 3 or 4 lines); a line break in `body` stays. No text is read as a command or as markup.
- `Pass` means the system took it. Whether it was on the screen cannot be known: a "do not disturb" setting hides it.
- `Error`: `NotifyMissing(why)` (nothing here can show it), `NotifyOff(why)` (turned off in the settings of Windows), `NotifyFailed(why)`, `NotifyMisuse(why)`; `notify.error_text(e)` -> `Text`. A program should go on after each of them.
- Tests: `n = notify.fake()` shows nothing; `notify.shown(n)` -> `[notify.Note]` is what it was given (`.title`, `.body`).
- Windows 10 and 11: a toast, through `powershell.exe` (about 0.3 s). It stands under the name "Windows PowerShell", with `app` below the text: an own name needs an installed shortcut.
- macOS: `osascript`. It stands under "Script Editor", with `app` as the subtitle. When notifications are off for that one, nothing appears and `show` still gives `Pass`.
- Linux: `notify-send` (package `libnotify-bin` or `libnotify`), which most desktops have. Not there: `NotifyMissing`. A server or container without a desktop: `NotifyFailed`.
- Not there: buttons, an own picture or sound, knowing that it was clicked, taking a message back.

```
use notify

rule tell(n notify.Notifier, files Int) Text
    when notify.show(n, "Backup done", f"{files} files saved")
        Pass(_) => "told"
        Fail(e) => "no notification: " + notify.error_text(e)
    end
end

rule told(files Int) [Text]
    n = notify.fake()
    _ = tell(n, files)
    notify.shown(n).map(x => x.title + ": " + x.body)
end

rule main(sys)
    os = sys.os()
    n = notify.open(sys.proc, os, "My backup")
    sys.print(tell(n, 12))
end

>> told(12) == ["Backup done: 12 files saved"]
```
