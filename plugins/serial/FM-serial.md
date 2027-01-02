# FM-serial

`use serial`: USB and other serial ports (Windows, Linux, macOS), by the system's own calls.

- `serial.ports(files)` -> `[serial.PortInfo] fails serial.Error`: `.path` (`COM3`, `/dev/ttyUSB0`, `/dev/cu.usbserial-110`), `.description`, `.manufacturer`, `.serial_number` (`""` when unknown), `.vendor_id`, `.product_id` (`Int?`, of a USB device).
- `serial.open(files, path, serial.config(baud))` -> `serial.Port fails Error`: `files` must be `sys.files`, a limited folder opens nothing. `config` is 8N1 without flow control; change `c.data_bits` (5-8), `c.parity` (`serial.NoParity`, `Even`, `Odd`, `Mark`, `Space`), `c.stop_bits` (1, 2), `c.flow` (`NoFlow`, `RtsCts`, `XonXoff`). `serial.configure(p, c)` changes an open port. A setting the port does not take is `SerialBadConfig`. Opening raises DTR and RTS (an Arduino restarts).
- `serial.read(p, max, ms)` -> `Bytes fails Error`: what is there (at most `max`), else it waits for the first byte up to `ms` (`0`: no wait, `-1`: no limit). Empty: nothing came.
- `serial.write(p, bytes)` (30 s), `serial.write_within(p, bytes, ms)` (`SerialTimeout`), `serial.write_some(p, bytes, ms)` -> `Int` taken. `serial.drain(p, ms)` -> `Bool`: the system holds nothing more to send.
- `serial.set_dtr(p, on)`, `serial.set_rts(p, on)` (not with `RtsCts`), `serial.lines(p)` -> `serial.Lines` (`dtr rts cts dsr ring carrier`; on Windows with `RtsCts`, `rts` reads true).
- `serial.close(p)`: also when the last copy of `p` is gone. It waits at most 1 s for unsent bytes, then drops them.
- Events, without waiting in `read`: `serial.watch(ev, p)` -> `Int` id; `ev.next` gives `event.Plugin(id, n)` when there is something to read, and the next one only after a `read`. An unplugged device gives one too, and `read` then fails `SerialGone`.
- `Error`: `SerialNoPort`, `SerialBusy`, `SerialDenied` (Linux: join the group `dialout` or `uucp`), `SerialBadConfig`, `SerialGone`, `SerialTimeout`, `SerialClosed`, `SerialUnsupported`, `SerialFailed(code, why)`; `serial.error_text(e)`, `serial.kind(e)`.
- Tests: `p = serial.fake()` (also `serial.open(fs.fake(..), ..)`), `serial.fake_on(ev)` with `ev = event.fake(..)` for `watch`. The device's side: `serial.fake_feed(p, bytes)`, `serial.fake_sent(p)` -> what was written, `serial.fake_lines(p, cts, dsr, ring, carrier)`, `serial.fake_unplug(p)`. A fake never waits.
- Systems: macOS has no `Mark` or `Space`. Root on Linux can open a port another program holds (no `SerialBusy`). Linux is tested on a pseudo-terminal only; Windows and macOS code has not been run.

```
use serial
use event

// one command, one line of answer
rule ask(p serial.Port, command Text) Text fails serial.Error
    serial.write(p, Bytes(command + "\r\n"))?
    answer = ""
    while not answer.ends_with("\n")
        b = serial.read(p, 100, 2000)?
        if b.is_empty
            return Fail(serial.SerialTimeout("no answer"))
        end
        answer += b.as_text.or("?")
    end
    Pass(answer.trim)
end

// prints what arrives, until the device goes
rule follow(ev event.Loop, p serial.Port, out io.Out) fails serial.Error
    id = serial.watch(ev, p)?
    while true
        when ev.next(-1)
            event.Plugin(who, _) =>
                if who == id
                    out.print(serial.read(p, 4096, 0)?.as_text.or("?"))
                end
            event.Stop => return Pass(Nothing)
            _ => Nothing
        end
    end
end

rule faked() Text fails serial.Error
    p = serial.fake()
    serial.fake_feed(p, Bytes("OK\r\n"))
    ask(p, "AT")
end

>> faked() == Pass("OK")

rule main(sys) fails Text
    found = serial.ports(sys.files).or_err("cannot list the ports")?
    if found.is_empty
        return Fail("no serial port")
    end
    p = serial.open(sys.files, found[0].path, serial.config(115200)).or_err("cannot open it")?
    follow(sys.events, p, sys.out).or_err("the port stopped")?
    Pass(Nothing)
end
```
