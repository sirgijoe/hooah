# FM-multipart

`use multipart` reads and writes `multipart/form-data` (file uploads) in pure Hooah. Part data is `Bytes`, byte for byte. It needs `rand` only for `build`, which takes the `rand.Source` you pass (`sys.random`; `rand.fake` only in tests).

## Types

- `Part(name Text, filename Text?, content_type Text, headers [Header], data Bytes)`. `filename` is `Absent` for a plain field and `Hold("")` for a file input left empty. `content_type` is `""` when the part has none. `headers` holds only the headers other than `Content-Disposition` and `Content-Type`; parsed names are lowercased. `Header(name, value)`.
- `Body(content_type Text, body Bytes)`: what `build` returns.
- `Limits(max_parts, max_header, max_total)`; `default_limits()` is 1000 parts, 16384 bytes of headers per part, 33554432 bytes (32 MiB) for the whole body.
- `Error`: `NotMultipart(why)` 415, `BadMultipart(why)` 400, `TooManyParts(limit)` 413, `PartHeaderTooLarge(limit)` 431, `MultipartTooLarge(limit)` 413, `BadPart(why)` 500 (from `build`). `error_status(e)`, `error_text(e)`.

## Rules

- `parse(content_type, body)` -> `[Part] fails Error`; `parse_with(content_type, body, limits)`.
- `boundary_of(content_type)` -> `Text fails Error`.
- `find(parts, name)` -> `Part?` (the first of that name).
- `field(name, value)`, `file(name, filename, content_type, bytes)` -> `Part`.
- `build(parts, rng)` -> `Body fails Error`. The boundary is `hua-` and 128 random bits in hex, drawn again if it occurs in a part.

## Never use a filename as a path

`filename` is whatever the client sent: `../../x`, `C:\x`, `con`, or empty. Pass it through `path.safe_name` before it names a file, and check for `""` first. Two texts can give the same safe name, so do not overwrite without asking (`files.write_new`).

## Server (with httpd)

```
use multipart
use httpd

rule upload(req httpd.Request) httpd.Response
    when multipart.parse(httpd.header(req, "content-type").or(""), req.body)
        Fail(e) => httpd.text_response(multipart.error_status(e), multipart.error_text(e))
        Pass(parts) => httpd.text_response(200, f"{parts.len} parts")
    end
end
```

`httpd.default_limits()` allows a 1 MiB body. For larger uploads set `max_body` in the server's `Limits`.

## Client

```
use multipart

rule send(client http.Client, rng rand.Source, url Text, photo Bytes) Int fails Text
    parts = [multipart.field("title", "cat"), multipart.file("photo", "cat.jpg", "image/jpeg", photo)]
    b = multipart.build(parts, rng).or_err("cannot build")?
    r = client.post(url, b.body, b.content_type).or_err("cannot send")?
    Pass(r.status)
end

>> send(http.fake({"http://x/up": "ok"}), rand.fake(1), "http://x/up", Bytes("jpg")) == Pass(200)
```

## What parse accepts

- The media type must be `multipart/form-data`, with a boundary of 1 to 70 RFC 2046 characters. A `Content-Type` over 1000 characters is refused.
- Lines end in CRLF only. A preamble and an epilogue are ignored; blanks after a boundary are allowed.
- Every part needs one `Content-Disposition: form-data` with a `name`. A repeated `name`, `filename`, `boundary`, `Content-Disposition` or `Content-Type` is an error.
- Any fault anywhere gives an `Error`, never the parts read so far.
- In a quoted name or filename, `\"` is a quote and `\\` is a backslash (curl); other backslashes stay. A browser's `%22`, `%0D`, `%0A` are NOT decoded (a literal `%22` in a name looks the same); decode them yourself if you want that. `filename*=` is not read (RFC 7578 forbids it in form data).
- `Content-Transfer-Encoding` other than `7bit`, `8bit`, `binary` is refused (no base64 or quoted-printable).

## What build refuses (`BadPart`)

An empty name; CR or LF in a name, filename, content type or header value; blanks around a content type or header value; a header name that is not a token, or is `Content-Disposition` or `Content-Type`. Limits are not applied when building. For an exact round trip write header names in lower case (parse lowercases them).

## Not supported

Streaming (the whole body is in memory, about twice its size while parsing), `multipart/mixed` and nested multipart, `filename*=`, transfer encodings.
