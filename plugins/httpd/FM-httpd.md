# FM-httpd

`use httpd` is an HTTP/1.1 server in Hooah over `net.Net`. It needs `net` and `signal` (both come from `main`: `sys.net`, `sys.signals`; tests use `net.fake()` and `signal.fake()`). It also uses the `url` and `stream` plugins (`requires`); its `needs` list `event` and `action` for `httpd.serve`. Hooah has no rule values, so the server cannot call your handler: you write the loop, one `httpd.step` per turn, and answer each ready request with `httpd.respond`. For TLS, a local socket, or a program that also waits for other things (timers, a window, children), use `httpd.serve` (below).

```
use httpd

rule handle(req httpd.Request) httpd.Response
    d = httpd.dispatch([httpd.Route("GET", "/hi/:who", "hi")], req)
    when d
        httpd.RouteMissing => return httpd.not_found()
        httpd.RouteWrongMethod(allow) => return httpd.method_not_allowed(allow)
        httpd.RouteFound(name, ps) => return httpd.text_response(200, "hi " + ps[0].value)
    end
end

rule main(sys)
    n = sys.net
    stop = sys.signals
    r = httpd.start(n, "127.0.0.1:8080", httpd.default_limits())
    when r
        Fail(e) => sys.print("cannot listen")
        Pass(first) =>
            srv = first
            done = false
            while not done
                st = httpd.step(n, srv, stop, 200)       // net.wait, accept, read, parse
                srv = st.server
                each job from st.jobs
                    srv = httpd.respond(n, srv, job, handle(job.req))
                end
                done = st.done                            // true after Ctrl-C once every answer is sent
            end
    end
end
```

A handler that can fail: `when may_fail(req)  Pass(r) => r  Fail(why) => httpd.server_error()` (a plain 500; keep `why` for your own log).

## Types

- `Header(name, value)`: request names are lowercased, values trimmed. Response names are written as given.
- `Request`: `method`, `target`, `path` (raw, percent-encoded, no query), `query` (raw, `""` when absent), `version` (`"1.1"` or `"1.0"`), `headers [Header]`, `body Bytes` (a chunked body is already joined).
- `Response(status Int, headers [Header], body Bytes)`.
- `Limits(max_line, max_head, max_headers, max_body, max_requests, max_conns, read_size)`; `default_limits()` is 8192, 16384, 64, 1048576, 100, 100, 16384.
- `ParseError`: `BadRequest(why)` 400, `RequestLineTooLong` 414, `HeaderTooLarge` 431, `TooManyHeaders` 431, `BodyTooLarge` 413, `UnsupportedVersion(v)` 505, `NotImplemented(why)` 501. `error_status(e)`, `error_text(e)`, `error_response(e)`.
- `Route(method, pattern, name)`; `Dispatch`: `RouteFound(name, params [url.Pair])`, `RouteWrongMethod(allow [Text])`, `RouteMissing`.
- `Server`, `Job(conn, req)`, `Stepped(server, jobs, done)`.

## Parsing (pure, no capability)

- `parse_request(bytes, limits)` -> `Parsed fails ParseError`: `NeedMore` (a valid start, not complete), or `Got(req, used)` where `used` is how many bytes the request took (the rest is the next, pipelined, request). A `Fail` is final for the connection. Any prefix of a valid request is `NeedMore`, never an error.
- Strict: CRLF line ends only (a bare LF is never a line end), request line `METHOD SP TARGET SP HTTP/1.x` with an upper-case method, target `*` or an origin-form path starting with one `/` (checked by `url.parse`: no `#fragment`, no bad `%XX`, no `http://...` form), no obsolete header folding, no bare CR or LF in headers, header names are tokens (no space before the colon), head must be valid UTF-8 without NUL, HTTP/1.1 needs exactly one `Host`. Other versions are 505.
- Body: `Content-Length` is digits only, one value only, over `max_body` is refused as soon as the head is in (413, before the body is read). `Transfer-Encoding` may be exactly `chunked` (HTTP/1.1 only; chunk sizes are 1 to 8 hex digits, extensions after `;` are ignored, trailers are read and dropped; the total is checked per chunk); any other coding is 501; both headers together are 400. Anything else has an empty body.
- Limits: `max_line` per request line and per header line, `max_head` for the whole head, `max_headers` header count (also trailers), `max_body` body bytes, `max_requests` per connection, `max_conns` at once (the next one is accepted and closed), `read_size` bytes per read. A line over the limit is refused even before its end arrives, so a buffer never grows past the limits plus one read.

## Request helpers

`header(req, name)` -> `Text?` (any case, first value), `wants_keep_alive(req)` (1.1: yes unless `Connection: close`; 1.0: only with `keep-alive`), `query_pairs(req)` -> `[url.Pair]` (decoded), `form_pairs(req)` (the body of an `application/x-www-form-urlencoded` request, else empty), `body_text(req)` -> `Text?`.

## Routing

`dispatch(routes, req)`: the first route whose method and pattern both match; `HEAD` matches `GET` routes. Patterns: literal segments, `:name` (one non-empty segment, percent-decoded), a last `*` (the rest, zero or more segments, parameter name `*`). `/a` and `/a/` differ. A segment that is not valid percent-encoding matches nothing. When only the path matched, `RouteWrongMethod(allow)` lists the methods (sorted, with `HEAD` next to `GET`); use `method_not_allowed(allow)`. Nothing matched: `RouteMissing`, use `not_found()`.

## Responses

- Builders: `text_response(status, text)`, `html_response`, `json_response` (the text is yours to make with `json.emit`), `bytes_response(status, content_type, bytes)`, `empty_response(status)`, `redirect(status, location)`, `with_header(resp, name, value)`, `not_found()`, `method_not_allowed(allow)`, `server_error()`, `error_response(parse_error)`, `header_of(resp, name)`, `reason(status)`.
- `render(resp, method, keep)` -> `Bytes` (what `respond` writes): `content-length` is always computed (a given `Content-Length`, `Transfer-Encoding` or `Connection` is dropped); `connection: close` when `keep` is false; `server: hooah-httpd`; `HEAD` keeps the length but sends no body; 1xx, 204 and 304 send no body (1xx and 204 and 304 no length). A status outside 100..599, or a header name that is not a token, or a value with CR or LF, becomes a plain 500 (no header injection).
- No `Date` header (the plugin has no clock): add one with `with_header` if you need it.

## The loop

- `start(n, addr, limits)` -> `Server fails net.Error` (listens; port 0 picks one, `port(n, srv)` tells which); `new_server(listener_id, limits)` for a listener you made. Hold the `Server` in a variable and reassign it from every `step` and `respond`.
- `step(n, srv, stop, ms)` -> `Stepped`: `n.wait` up to `ms` on the listener and every connection that is not waiting for an answer, accepts, reads, parses. `jobs` are the complete requests (at most one per connection per turn; a connection with a request in hand is not read again until you `respond`, so pipelined requests are answered in order, one per turn). A malformed or over-limit request gets its error answer (with `connection: close`) and the connection closes; a client that closes, or a failed read, drops the connection quietly. A connection accepted in one `step` is read on the next `step`, so after a client connects a test or loop calls `step` again (with `ms` 0 is fine) before its request shows up in `jobs`.
- `respond(n, srv, job, resp)` -> `Server`: writes the answer without waiting; what the client does not take at once is kept and sent by later `step` calls, so keep calling `step`. The connection stays open when the client wants keep-alive, fewer than `max_requests` were served on it, and no stop is pending; else it is closed after the write. A job whose connection is gone is ignored; a failed write drops the connection.
- Stop: when `stop.requested()` the listener and idle connections close, answers still owed go out with `connection: close`, and `done` is true when no connection is left. Keep calling `step` until `done`.

## Over streams, in an event loop: `httpd.serve`

The same server (parsing, limits, keep-alive, answers in order) over any `stream.Listener`: `stream.listen_net(n, id)`, `stream.listen_local(l, id)`, `tls.listener(n, id, cert, key)`. Your program does the one wait and hands over every event.

```
use event
use httpd
use tls

rule serve_all(ev event.Loop, n net.Net, id Int, cert Bytes, key Bytes)
    svc = httpd.serve(ev, tls.listener(n, id, cert, key), httpd.default_limits())
    while true
        e = ev.next(httpd.wait_ms(svc, -1))
        if e == event.Stop                      // after ev.watch_signal(sys.signals)
            svc = httpd.stop(svc)
        end
        t = httpd.turn(svc, e)                  // every event, also those that are not the server's
        svc = t.service
        each job from t.jobs
            svc = httpd.reply(svc, job, httpd.text_response(200, "hi " + job.req.path))
        end
        if t.done
            break
        end
    end
end
```

- `serve(ev, lis, limits)` -> `Service`: watches the listener on `ev`; `lis` is open already, and closed by `stop`. A `Service` holds actions, so it is a capability: keep it in a variable and take the new one from every call.
- `wait_ms(svc, ms)` -> `Int`: give this to `ev.next`, always: `ms`, but at most 20 while a client has not taken all of its answer, and 0 when more is known to be waiting (TLS holds bytes no event reports).
- `turn(svc, e)` -> `Turned` (`.service`, `.jobs [Job]`, `.done Bool`): never waits. `reply(svc, job, resp)` -> `Service`: never waits; answer now or many turns later (a child, a timer). Until then that client is not watched, so what else it sends wakes nobody.
- `stop(svc)` -> `Service`: closes the listener and idle connections; answers still owed go out with `connection: close`, then `done` is true.
- A TLS client that says nothing, or one that does not read, holds up nobody. It still holds one of the `max_conns` places: there is no timeout unless you make one (`ev.timer_once`).

## Limits in v0.1

- One thread, one loop: a handler that is slow holds up every connection. A client that reads slowly does not. There is no idle, read or write timeout (no clock): a silent client, or one that never takes its answer, holds one of the `max_conns` slots (and the answer in memory) until it closes. While stopping, a client that takes nothing is dropped after about 5 s.
- `Expect: 100-continue` is not answered (the client sends the body after a delay); no `Upgrade` or WebSockets, no TLS with `start` / `step` (use `httpd.serve`), no `Range`, compression, `Date` or HTTP/2. Absolute-form targets and `CONNECT` are 400. Request header values may hold any character except CR, LF and NUL (no other control-character check). Non-UTF-8 head bytes are 400 (no Latin-1 headers).
- A `Server` holds a list of connections, so each `step` is linear in the number of connections (fine for 100).
