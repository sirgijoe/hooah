# FM-websocket

`use websocket` is a WebSocket (RFC 6455) client and server in Hooah over `net.Net` and the `tls` plugin (`wss://`). It needs `net` and `rand` (the client masks every frame with random keys: pass `sys.random`, tests pass `rand.fake(seed)`) and `requires` the `tls` plugin. The module is `websocket`, so the error type is `websocket.Error`. SHA-1 for the handshake is `hash.sha1_raw` (core already has it); masking uses a 64 KB xor table in `data/xor.bin` because Hooah has no bit operators.

- **Values, not objects:** a `Conn` is a value. `recv` gives a `Recv(conn, event)`: keep the new `conn`. Sending does not change it (`close` does: it returns the new `Conn`). Hooah has no threads and no rule values, so you write the loop.
- **Client:** `websocket.connect(n, rng, "wss://host/path?q=1", cfg)` -> `Conn fails Error` (TCP or TLS connect, opening handshake, waits up to `cfg.timeout_ms` per step). Step by step: `start_client(n, rng, url, cfg)` sends the request, `advance(n, c, ms)` finishes it (state 0 until done; with `ms` 0 it never waits). Over a link you made: `client_over(n, rng, link, host, path, cfg)` with `plain_link(id)` or `tls_link(tlsconn)`.
- **Server:** `websocket.accept(n, listener, cfg, ms)` (accepts a TCP connection, does the handshake), or `start_server(n, listener, cfg, ms)` then `advance`, or `server_over(link, cfg)` for a connection you accepted yourself (`tls.accept(..)` for `wss`). `cfg.paths` / `cfg.origins` restrict what the server accepts (404 / 403), `cfg.protocols` are the sub-protocols it supports (the first one the client offered that you support is chosen; `c.protocol`). After the handshake `c.path` (with the query), `c.protocol`, `websocket.header(c.request_headers, "origin")` tell what the client asked.
- **Send:** `send_text(n, c, text)`, `send_binary(n, c, bytes)` (a message longer than `cfg.frame_size` goes as several frames), `send_text_parts` / `send_binary_parts` (exactly these fragments), `ping(n, c, bytes)`, `pong`, `close(n, c, code, reason)` (code 1005 sends none; moves to state 2), `shutdown(n, c)` (closes the socket, never fails). Control data is at most 125 bytes, a close reason 123. `is_open(c)` is true while sending is allowed.
- **Receive:** `recv(n, c, ms)` -> `Recv fails Error`; `ms` 0 = do not wait, -1 = no limit (per read). The `Event` is `TextMessage(text)`, `BinaryMessage(body)`, `PingFrame(body)` (already answered with a pong unless `with_auto_pong(cfg, false)`), `PongFrame(body)`, `CloseFrame(code, reason)` (code 1005 = none; the close is echoed, state 3, then `shutdown`) or `NoMessage` (nothing finished in time). Fragments are joined; a control frame may come between them.
- **`websocket.Error`:** `WsHandshake` (refused or malformed opening), `WsProtocol` (frame rules broken: reserved bits, unknown opcode, fragmented or long control frame, wrong mask direction, bad length form, bad close code), `WsTooBig` (frame over `max_frame` or message over `max_message`; refused from the frame header, before the payload arrives), `WsBadUtf8` (text or close reason not UTF-8), `WsClosed` (the peer vanished without a close frame, or you used a closed connection), `WsTimeout`, `WsConnect`, `WsTls`, `WsIo` (a bad argument or call out of order). `?` needs `fails websocket.Error`. After any failure of `advance`, `recv`, `connect`, `accept` the socket is closed (a broken stream first gets a close frame with code 1002 / 1007 / 1009).
- **Settings:** `default_config()` -> 1 MiB messages and frames, 16 KiB outgoing frames, 15 s steps, bundled TLS roots, pings answered; `with_limits(cfg, max_message, max_frame)`, `with_frame_size`, `with_timeout`, `with_protocols`, `with_headers` (extra client request headers such as `Origin`; names the library sets are refused), `with_origins`, `with_paths`, `with_tls`, `with_auto_pong`.
- **Pure pieces (no capability):** `parse_frame(bytes, server, max_payload)` -> `FrameMore` or `FrameGot(frame, used)` (`server` true when the bytes come from a client, which must mask), `encode_frame(opcode, fin, payload, key)` (empty key = unmasked, else 4 bytes), `apply_mask`, `accept_key(key)`, `client_request`, `server_response`, `server_refusal(code)`, `valid_close_code`.
- **Limits:** no extensions (permessage-deflate is never offered; a server that answers with one is refused), no automatic reconnect, no per-message deadline (waits are per read, so a peer that drips one byte per wait can hold `recv` for up to 100000 reads, then it gives `NoMessage`); a text message holding a NUL byte is `WsBadUtf8` because Hooah `Text` cannot hold NUL (send such data as binary); about 100 ms per MB for masking on a modern PC; a client takes `rand.Source`, so its mask keys are only as good as that source (`sys.random` is the operating system's). Windows and macOS follow `net` and `tls` (UNTESTED-WIN / UNTESTED-MAC).

```
use websocket

rule main(sys) fails Text
    cfg = websocket.default_config()
    c = websocket.connect(sys.net, sys.random, "wss://echo.example.test/", cfg).or_err("cannot connect")?
    websocket.send_text(sys.net, c, "hello").or_err("cannot send")?
    r = websocket.recv(sys.net, c, 5000).or_err("no answer")?
    when r.event
        websocket.TextMessage(t) => sys.print(t)
        _ => sys.print("something else")
    end
    c2 = websocket.close(sys.net, r.conn, 1000, "bye").or(r.conn)
    websocket.shutdown(sys.net, c2)
end
```

A server loop (one connection at a time; a real server keeps a list of `Conn` values and polls each with `recv(n, c, 0)`):

```
use websocket

rule serve_one(n net.Net, listener Int) Nothing fails Text
    cfg = websocket.default_config()
    c = websocket.accept(n, listener, cfg, 10000).or_err("no client")?
    while true
        r = websocket.recv(n, c, 1000).or_err("connection ended")?
        c = r.conn
        when r.event
            websocket.TextMessage(t) => websocket.send_text(n, c, t).or_err("send failed")?
            websocket.CloseFrame(code, why) =>
                websocket.shutdown(n, c)
                return Pass(Nothing)
            _ => c = c
        end
    end
    Pass(Nothing)
end
```
