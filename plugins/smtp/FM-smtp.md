# FM-smtp

`use smtp` is an SMTP client (RFC 5321) and a message builder (RFC 5322 / MIME) in Hooah over `net.Net` and the `tls` plugin. It needs `net` and `requires` the `tls` plugin. A `Conn` is a value: every call that talks to the server returns the new one. There is no server side.

- **One call:** `smtp.send_mail(n, opts, msg)` -> `Text fails smtp.Error` (the server's final reply, usually with the queue id): connect, EHLO, STARTTLS when asked, login when `opts.username` is set, send, QUIT. `opts = smtp.submission("smtp.example.org")` (port 587, STARTTLS) or `smtp.smtps(host)` (port 465, TLS from the first byte) or `smtp.options(host, port, security)` with `smtp.SmtpPlain`, `smtp.SmtpStartTls`, `smtp.SmtpImplicitTls`; then `with_login(o, user, password)`, `with_helo(o, name)`, `with_auth(o, smtp.AuthPlain | smtp.AuthLogin | smtp.AuthAuto)`, `with_timeout(o, ms)`, `with_tls(o, tls.Options)`.
- **Step by step:** `smtp.connect(n, o)` (connect and read the 220), `ehlo(n, c, name)` (falls back to HELO; extensions land in `c.caps`, `capability(c, "SIZE")`), `starttls(n, c)` (the server must offer it; then call `ehlo` again), `auth(n, c, user, password, method)`, `send(n, c, msg)`, `send_raw(n, c, sender, recipients, text)` (your own message text, dot-stuffed for you; sender "" is `<>`), `rset`, `noop`, `quit(n, c)` / `close(n, c)` (never fail). Over a socket you made: `over_plain(id, o)` or `over_tls(tlsconn, o)`, then `greeting(n, c)`. Step-wise STARTTLS: `starttls_begin` then `starttls_advance(n, c, ms)` until `c.pending` is false.
- **Safety:** a password is never sent over a connection that is not encrypted (`SmtpUnsupported`) unless you call `allow_plain_auth_for_tests(o)` (a local test server). `starttls` never falls back to plain when the server lacks it, and refuses data that arrives together with the 220 (`SmtpProtocol`, the classic injection). Replies are read strictly; a recipient the server rejects stops the transaction, the server is reset with RSET, and the error is typed. Addresses and header values with line breaks are `BadMessage`, so a message cannot inject headers or commands.
- **`smtp.Error`:** `SmtpConnect`, `SmtpTls` (handshake or certificate), `SmtpTimeout`, `SmtpClosed` (hung up), `SmtpProtocol`, `SmtpUnsupported` (no STARTTLS, no AUTH method, password in the clear), `Transient(code, text)` (4yz: try later), `Permanent(code, text)` (5yz), `AuthFailed(code, text)` (530, 534, 535, 538), `BadMessage` (cannot be sent as written, or over the server's SIZE), `SmtpIo` (call out of order, bad argument). `smtp.is_transient(e)` is true for `Transient`, `SmtpTimeout`, `SmtpClosed`, `SmtpConnect`. `?` needs `fails smtp.Error`.
- **Messages:** `smtp.message(sender, [to], subject, text)` then `with_cc`, `with_bcc` (receive the message, not named in it), `with_reply_to`, `with_html(m, html)` (multipart/alternative), `attach(m, filename, content_type, bytes)` (multipart/mixed, base64, RFC 2231 names for non-ASCII), `with_header(m, name, value)`, `with_date(m, text)` / `rfc5322_date(ms)`, `with_message_id`. `render(m)` is the text that goes after DATA (pure, no capability); `dot_stuff(text)` does the transparency rule and the end mark. Addresses are `user@host` or `Name <user@host>` (`mailbox(text)`); ASCII only (no SMTPUTF8). A subject or display name with non-ASCII characters becomes RFC 2047 `=?UTF-8?B?..?=` words (`encode_header`); a body that is not plain ASCII or has lines over 998 bytes goes base64. Boundaries come from a hash of the content, so a render is the same every time.
- **Limits:** no pipelining, no SMTPUTF8 or 8BITMIME, no DSN, no CRAM-MD5 or XOAUTH2, no server side, no automatic retry (use `is_transient`). **STARTTLS cannot finish yet:** the `tls` plugin has no call to start TLS on a socket that is already open, so `starttls` fails with `SmtpUnsupported` after the server said 220 (use port 465 and `SmtpImplicitTls` meanwhile). The fix is two small rules in `tls` (`tls.wrap_client`, `tls.wrap_server`) and one in `smtp` (`_wrap_socket`); it is written and tested (see the design folder `smtp-starttls`). Windows and macOS follow `net` and `tls`.

```
use smtp

rule main(sys) fails Text
    o = smtp.with_login(smtp.smtps("smtp.example.org"), "me@example.org", "app-password")
    m = smtp.message("Me <me@example.org>", ["you@example.com"], "Grüße", "Hello!\nThis line is fine.\n.A leading dot is fine too.")
    m = smtp.with_date(m, smtp.rfc5322_date(sys.clock.now_ms))
    m = smtp.attach(m, "notes.txt", "text/plain", Bytes("attached"))
    when smtp.send_mail(sys.net, o, m)
        Pass(reply) => sys.print(f"sent: {reply}")
        Fail(e) =>
            when e
                smtp.Transient(code, text) => sys.print(f"try later: {code} {text}")
                smtp.Permanent(code, text) => sys.print(f"refused: {code} {text}")
                _ => sys.print("could not send")
            end
    end
end
```
