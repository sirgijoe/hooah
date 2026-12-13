# FM-url

`use url` encodes and decodes percent-escapes, parses and builds URLs, handles query strings and resolves relative references (RFC 3986 subset). It is pure: no capability, nothing to fake.

```
use url

rule main(sys) fails Text
    u = url.parse("https://example.com:8443/a%20b/c?q=1&q=2#top")?
    sys.print(u.host.or(""))                       // example.com
    pairs = url.query_parse(u.query.or(""))
    sys.print(url.query_all(pairs, "q").join(","))  // 1,2
    next = url.join(u, url.parse("../d?x=y")?)?
    sys.print(url.emit(next))                       // https://example.com:8443/d?x=y
    sys.print(url.encode("a b/é"))                  // a%20b%2F%C3%A9
end
```

## Types

- `Url`: `scheme Text?`, `userinfo Text?`, `host Text?`, `port Int?`, `path Text`, `query Text?`, `fragment Text?`. `Absent` and empty differ: `a` has no query, `a?` has an empty one. `host` keeps its brackets for IPv6 (`[::1]`). `query` and `fragment` are stored without `?` and `#`. Every component stays percent-encoded exactly as written; only `decode` and `query_parse` decode. Build one by hand with `Url(scheme, userinfo, host, port, path, query, fragment)`.
- `Pair`: `name Text`, `value Text` (decoded).

## Percent-encoding

- `encode(text)` -> `Text`: encode one component. Only `A-Z a-z 0-9 - . _ ~` stay; every other character becomes `%XX` over its UTF-8 bytes, uppercase hex (space is `%20`, `/` is `%2F`, `+` is `%2B`).
- `encode_path(text)` -> `Text`: the same, but `/` stays.
- `decode(text)` -> `Text fails Text`: `%XX` to bytes, then UTF-8. `+` stays a plus here (only `query_parse` reads it as a space). Fails on `%` without two hex digits, on bytes that are not valid UTF-8, and on `%00` (Hooah text holds no NUL). Characters outside ASCII in the input pass through unchanged.
- `decode(encode(t)) == t` for every text `t` without a NUL.

## Parse and emit

- `parse(text)` -> `Url fails Text`: accepts any URI reference. With a scheme it is absolute (`http://h/p?q#f`, `mailto:a@b.c`, `file:///x`, `urn:x:y`, any generic scheme); without one it is relative (`../x`, `/p`, `?q`, `#f`, `""`, `//host/p`). Scheme case is kept as written (use `normalize`).
- Strict rules: only ASCII `A-Za-z0-9 - . _ ~ ! $ & ' ( ) * + , ; = : @ / ?` plus `%XX`, `#` (once) and `[ ]` (IPv6 host only) are accepted, so a space, control character, `<>"\^`{|}` or a non-ASCII character fails. Write them with `encode`. Scheme: letter then letters, digits, `+ - .`. Port: digits, 0 to 65535 (empty `host:` means no port). `http` and `https` need a host; `mailto` must not start with `//`. Two `@` in the authority fail. IPv6 literals are checked for hex digits, `:` and `.` only; IPvFuture (`[v1.x]`) is not supported.
- Errors are one sentence `what is wrong; what to write`, for example `character ' ' is not allowed in the URL at position 10; write it as %20`. The tests pin the wording.
- `emit(u)` -> `Text`: `scheme:` `//userinfo@host:port` path `?query` `#fragment`, each only when present. `emit(parse(t)) == t` except an empty port (`host:`) is dropped and leading zeros in a port are lost (`:080` gives `:80`).
- `is_absolute(u)` -> `Bool`: has a scheme.

## Query strings

- `query_parse(text)` -> `[Pair]`: text without the leading `?`. Splits on `&`, then at the first `=`; both sides are decoded, and `+` and `%20` both give a space (`%2B` is a plus). Empty pieces are skipped, `a` gives value `""`, `=v` gives name `""`. Repeated names are kept in order. A piece that is not valid percent-encoding stays as written; this rule never fails.
- `query_emit(pairs)` -> `Text`: `name=value` joined with `&`, in order, each side encoded with `encode`: a space is `%20` (never `+`), a plus is `%2B`. Every pair is written with `=` (`a=` for an empty value). No leading `?`. `query_parse(query_emit(p)) == p` for every list of pairs.
- `query_get(pairs, name)` -> `Text?` (first value), `query_all(pairs, name)` -> `[Text]` (all, in order), `with_query(u, pairs)` -> `Url` (replaces the query).

## Resolving and normalising

- `join(base, ref)` -> `Url fails Text`: RFC 3986 section 5.2.2 strict resolution of `ref` against `base`; fails when `base` has no scheme. The result has `ref`'s fragment, never `base`'s. `join_text(base, ref)` -> `Text fails Text` does parse, join and emit (parse errors come back unchanged). The tests run every example of RFC 3986 section 5.4.
- `remove_dot_segments(path)` -> `Text` (RFC 5.2.4; a `..` above the root is dropped).
- `normalize(u)` -> `Url`: lowercase scheme and host, uppercase hex in `%XX`, escapes of unreserved characters decoded (`%7E` is `~`), `.` and `..` removed, default port dropped (http 80, https 443), empty path becomes `/` for http and https. Nothing else (no trailing-slash or query-order changes, no IDN, no decoding of reserved escapes). `normalize_text(text)` -> `Text fails Text`.

## Limits in v0.1

- The RFC 5.4.2 example `http:g` (no host after an http scheme) is rejected by `parse` by design, because `http` and `https` need a host; every other RFC 5.4 example passes.
- Not decoded or validated beyond syntax: user info and host are not interpreted (no IDN or punycode, no IPv4 range check, no DNS name rules).
- No `application/x-www-form-urlencoded` multipart, no `;` as a query separator, no nested keys (`a[b]=1`).
- A hand-built or joined `Url` with no host and a path starting `//` emits text that parses back as an authority; avoid such paths.
- Name clash note: record fields are `name` and `value` (a field called `values` or `keys` would read as the map methods).
