# FM-sigv4

`use sigv4` is a pure-Hooah AWS Signature Version 4 request signer built on the core `hash` module (`hash.sha256`, `hash.hmac_sha256`, `hash.hmac_sha256_raw`). It requires no capabilities (`needs: []`), never reads the system clock, and never sends HTTP requests: callers pass `amz_date` (`YYYYMMDDTHHMMSSZ`) and `Request` values and receive signed headers or presigned query strings.

- **Types:**
  - `Error`:
    - `AwsMisuse(why Text)` — empty credentials, empty region/service/method, missing `host` header, empty header name, malformed `amz_date` (not `YYYYMMDDTHHMMSSZ`), or `expires_sec` outside `1..604800` in `presign`.
  - `Credentials`: `access_key Text`, `secret_key Text`, `session_token Text` (`""` when unused).
  - `Request`: `method Text`, `path Text`, `query {Text: Text}`, `headers {Text: Text}`, `body Bytes`.
  - `Signed`: `authorization Text`, `headers {Text: Text}` (lowercased, with `x-amz-date`, optional `x-amz-security-token`, and `authorization`), `canonical_request Text`, `string_to_sign Text`, `signature Text`.
  - `Presigned`: `url_query Text`, `canonical_request Text`, `string_to_sign Text`, `signature Text`.

- **Rules:**
  - `uri_encode(s Text, encode_slash Bool) Text` — RFC 3986 percent-encoding (`encode_slash: false` preserves `/` for URI paths).
  - `signing_key(secret_key Text, date_stamp Text, region Text, service Text) Bytes` — 4-step HMAC-SHA256 key derivation.
  - `sign(creds Credentials, region Text, service Text, amz_date Text, req Request) Signed fails Error` — computes `Authorization` header and updated header map.
  - `presign(creds Credentials, region Text, service Text, amz_date Text, expires_sec Int, req Request) Presigned fails Error` — computes `UNSIGNED-PAYLOAD` presigned query string (`expires_sec` in `1..604800`).
  - `error_text(e Error) Text` — formats `sigv4.Error` as a one-line string.

- **Not supported:** Sending HTTP requests directly, reading AWS credentials/environment/EC2 metadata, SigV4a (ECDSA), S3 chunked payload streaming (`STREAMING-AWS4-HMAC-SHA256-PAYLOAD`).

- **Common mistakes:**
  - Omitting the `Host` header from `Request.headers` (returns `Fail(AwsMisuse(...))`).
  - Passing `amz_date` in ISO-8601 extended format like `"2026-12-14T12:00:00Z"` instead of basic `"20261214T120000Z"` (returns `AwsMisuse`).
  - Passing `expires_sec` > `604800` (7 days) to `presign` (returns `AwsMisuse`).
  - Sending the request with different header casing/values than `Signed.headers` (use `Signed.headers` directly with `http.Client`).

### Examples

1. Sign a GET request (AWS SigV4 `get-vanilla` vector):
```
use sigv4

rule sign_demo() Text fails sigv4.Error
    creds = sigv4.Credentials("AKIDEXAMPLE", "wJalrXUtnFEMI/K7MDENG+bPxRfiCYEXAMPLEKEY", "")
    req = sigv4.Request("GET", "/", {Text: Text}(), {"Host": "example.amazonaws.com"}, Bytes(""))
    s = sigv4.sign(creds, "us-east-1", "service", "20150830T123600Z", req)?
    Pass(s.signature)
end

>> sign_demo() == Pass("5fa00fa31553b73ebf1942676e86291e8372ff2a2260956d9b8aae1d763fbf31")
```

2. Error handling:
```
use sigv4

rule try_sign(dt Text) Text
    creds = sigv4.Credentials("AKID", "SECRET", "")
    req = sigv4.Request("GET", "/", {Text: Text}(), {"Host": "s3.amazonaws.com"}, Bytes(""))
    when sigv4.sign(creds, "us-east-1", "s3", dt, req)
        Fail(e) => sigv4.error_text(e)
        Pass(s) => s.signature
    end
end

>> try_sign("bad-date") == "misuse: amz_date must be 16 chars `YYYYMMDDTHHMMSSZ`"
>> try_sign("20150830T123600Z").len == 64
```

3. Presign an S3 GET URL:
```
use sigv4

rule presign_s3() Text fails sigv4.Error
    creds = sigv4.Credentials("AKIDEXAMPLE", "SECRET", "tok")
    req = sigv4.Request("GET", "/bucket/report.pdf", {Text: Text}(), {"Host": "s3.us-east-1.amazonaws.com"}, Bytes(""))
    p = sigv4.presign(creds, "us-east-1", "s3", "20261214T120000Z", 900, req)?
    Pass(p.url_query)
end

>> presign_s3().or("").contains("X-Amz-Expires=900")
>> presign_s3().or("").contains("&X-Amz-Signature=")
```

4. Sign a POST request with body:
```
use sigv4

rule post_with_body() Text fails sigv4.Error
    creds = sigv4.Credentials("AKID", "SECRET", "")
    hdrs = {"Host": "sts.amazonaws.com", "Content-Type": "application/x-www-form-urlencoded"}
    req = sigv4.Request("POST", "/", {Text: Text}(), hdrs, Bytes("Action=GetCallerIdentity&Version=2011-06-15"))
    s = sigv4.sign(creds, "us-east-1", "sts", "20261214T120000Z", req)?
    Pass(s.headers["authorization"])
end

>> post_with_body().or("").starts_with("AWS4-HMAC-SHA256 ")
```
