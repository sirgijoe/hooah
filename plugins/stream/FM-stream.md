# FM-stream

`use stream` gives one shape to everything that carries bytes both ways: a TCP connection, a local socket, a child program, a TLS connection. A program written against `stream.Stream` and `stream.Listener` works over all of them, and over `stream.fake()` in a test. It needs `net`, `local`, `proc` and `event`; it opens nothing itself.

- **`stream.Stream`** is a record of actions: `.id Int`, `.read(max, ms)` -> `Bytes fails stream.Error`, `.write_some(data, ms)` -> `Int fails stream.Error`, `.close()`, `.watch(ev)`, `.unwatch(ev)`. **`stream.Listener`**: `.id Int`, `.accept(ms)` -> `stream.Stream fails stream.Error`, `.close()`, `.watch(ev)`, `.unwatch(ev)`. Times are ms: `0` = do not wait, `-1` = no limit.
- **Makers:** `stream.of_net(n, conn)`, `stream.of_local(l, conn)`, `stream.of_proc(runner, id)` (an id of `start_rw`) -> `stream.Stream`; `stream.listen_net(n, listener)`, `stream.listen_local(l, listener)` -> `stream.Listener`; in the `tls` plugin `tls.stream(n, c)` and `tls.listener(n, listener, cert, key)`. They take an id that is open already. From then on use and close it through the stream only.
- **`read`** gives 1 to `max` bytes; empty Bytes means the other side closed. **A read that gave `max` bytes may have more waiting that no event will report** (TLS holds decoded bytes), so read again before you wait. A read that gave fewer has emptied it.
- **`write_some`** says how many bytes were taken, `0` when none within `ms`. Give the rest again, from the first byte that was not taken: over TLS any other bytes there are refused. A child's input takes everything, however long the child needs to read it.
- **`stream.Error`:** `Closed` (used after `close`), `TimedOut` (nothing within `ms`; over TLS also while the handshake goes on), `Failed(reason)` (the text of the error underneath). Closing twice is harmless.
- **Waiting:** `s.watch(ev)`, then `ev.next(ms)` gives `event.Net(s.id)` when there is something to read or accept (`event.Proc(s.id)` for a child). `s.unwatch(ev)` stops that until the next `watch`: use it while you must not read yet, or `next` gives the same event at once, for ever; what waits stays there. No event says that a slow peer takes bytes again: while you owe it some, wait a few ms at a time.
- **Test:** `stream.fake()` -> `stream.Pair`: what `.a` writes, `.b` reads. An `event.fake` loop can watch both.
- A record of actions is a capability: keep it in a variable, a record or a list, and go through a list with `each` (`.any` and `.keep` take no actions). A plugin cannot take a `stream.Stream` as a parameter (a plugin takes no `action`), so code that is given streams belongs to your program.

```
use stream

// every byte until the other side closes
rule drain(s stream.Stream) Bytes fails stream.Error
    got = Bytes("")
    while true
        b = s.read(65536, 10000)?
        if b.is_empty
            return Pass(got)
        end
        got = got.concat(b)
    end
    Pass(got)
end

rule main(sys) fails Text
    l = sys.local
    id = l.connect("/tmp/service.sock", 2000).or_err("nobody is there")?
    s = stream.of_local(l, id)
    defer s.close()
    _ = s.write_some(Bytes("status\n"), 1000).or_err("cannot send")?
    sys.print(drain(s).or_err("cannot read")?.as_text.or("(not text)"))
    Pass(Nothing)
end
```
