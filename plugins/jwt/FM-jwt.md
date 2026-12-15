# FM-jwt

`use jwt` is a pure-Hooah JSON Web Token (RFC 7515 / RFC 7519) encoder and verifier supporting HMAC-SHA algorithms `HS256`, `HS384`, and `HS512`. It requires no capabilities (`needs: []`) and never reads the system clock: all time-based claim checks (`exp`, `nbf`, `iat`) use the Unix timestamp (`now_sec Int`) supplied by the caller. Signatures are compared in constant time, and `alg: none` is always rejected.

- **Types:**
  - `Alg`: `JwtHS256`, `JwtHS384`, `JwtHS512`.
  - `Error`:
    - `JwtMalformed(why Text)` — token does not have 3 dot-separated segments, invalid unpadded base64url, non-UTF-8 header/claims, invalid JSON, or non-object claims.
    - `JwtBadHeader(why Text)` — header is not a JSON object, missing string `alg`, `alg` is `none` (any case), unsupported `alg`, or `alg` is not in `Options.allowed`.
    - `JwtBadSig(why Text)` — constant-time HMAC signature check failed.
    - `JwtExpired(why Text)` — `exp <= now_sec - leeway_sec`.
    - `JwtNotYet(why Text)` — `nbf > now_sec + leeway_sec` or `iat > now_sec + leeway_sec`.
    - `JwtBadClaim(why Text)` — missing required `exp`, `iss` mismatch, `aud` mismatch, or non-numeric `exp`/`nbf`/`iat`.
    - `JwtMisuse(why Text)` — `claims` passed to `encode` is not a `json.Map`, `Options.allowed` is empty, or `Options.leeway_sec < 0`.
  - `Options`: verification settings (`allowed [Alg]`, `issuer Text?`, `audience Text?`, `leeway_sec Int`, `require_exp Bool`).
  - `Token`: decoded JWT (`header json.Value`, `claims json.Value`, `alg Alg`).

- **Options & Defaults:**
  - `options() Options` — defaults: `allowed [JwtHS256]`, `issuer Absent`, `audience Absent`, `leeway_sec 0`, `require_exp false`.
  - `with_algs(o Options, allowed [Alg]) Options` — sets allowed algorithms.
  - `with_issuer(o Options, iss Text) Options` — requires `iss` claim to equal `iss`.
  - `with_audience(o Options, aud Text) Options` — requires `aud` claim (string or list of strings) to contain `aud`.
  - `with_leeway(o Options, seconds Int) Options` — sets clock-skew leeway in seconds (`>= 0`).
  - `require_exp(o Options) Options` — fails with `JwtBadClaim` if `exp` is absent.

- **Encode, Decode & Verify:**
  - `alg_name(a Alg) Text` — returns `"HS256"`, `"HS384"`, or `"HS512"`.
  - `encode(alg Alg, claims json.Value, secret Bytes) Text fails Error` — encodes `{"alg": ..., "typ": "JWT"}` + `claims` (must be `json.Map`) and signs with `secret`.
  - `encode_with_header(alg Alg, header {Text: json.Value}, claims json.Value, secret Bytes) Text fails Error` — encodes with custom header fields (`alg` is set to `alg_name(alg)`).
  - `decode_unverified(token Text) Token fails Error` — parses header and claims without verifying the signature (still rejects `alg: none` and unknown `alg`).
  - `verify(token Text, secret Bytes, now_sec Int, o Options) Token fails Error` — verifies `alg` against `o.allowed`, checks signature in constant time, and validates `exp`, `nbf`, `iat`, `iss`, and `aud` against `now_sec`.

- **Claim Helpers & Errors:**
  - `claim_text(t Token, key Text) Text?`, `claim_int(t Token, key Text) Int?`, `claim_bool(t Token, key Text) Bool?`.
  - `error_text(e Error) Text`.

- **Not supported:** Asymmetric algorithms (`RS256`, `ES256`, `EdDSA`), JWE encryption, `alg: none`, `jwk`/`jku`/`x5u` key fetching.

- **Common mistakes:**
  - Verifying an `HS384` or `HS512` token with default `jwt.options()` (the default `allowed` list is `[JwtHS256]` only; use `jwt.with_algs(jwt.options(), [jwt.JwtHS512])`).
  - Passing padded base64 (`=`) or standard base64 (`+`, `/`) in a JWT segment (RFC 7515 requires unpadded base64url; `JwtMalformed` is returned).
  - Passing `now_sec` in milliseconds instead of seconds (`exp`/`nbf`/`iat` are Unix seconds, so milliseconds make every token appear expired).
  - Passing a non-object `json.Value` (such as `json.List`) to `encode` (returns `Fail(JwtMisuse(...))`).
  - Trusting `decode_unverified` for authorization (it does not verify the signature; always use `verify`).

### Examples

1. Sign and verify with `exp` and `iss`:
```
use jwt

rule sign_and_check(now_sec Int) Text
    claims = json.Map({"sub": json.Text("user-7"), "iss": json.Text("auth.local"), "exp": json.Int(2000)})
    sec = Bytes("my-signing-secret")
    tok = jwt.encode(jwt.JwtHS256, claims, sec).or("")
    o = jwt.with_issuer(jwt.require_exp(jwt.options()), "auth.local")
    when jwt.verify(tok, sec, now_sec, o)
        Fail(e) => jwt.error_text(e)
        Pass(t) => jwt.claim_text(t, "sub").or("")
    end
end

>> sign_and_check(1500) == "user-7"
>> sign_and_check(2000) == "expired: JWT has expired"
```

2. Error handling:
```
use jwt

rule classify(e jwt.Error) Text
    when e
        jwt.JwtExpired(w) => f"expired: {w}"
        jwt.JwtBadSig(w) => f"forged: {w}"
        jwt.JwtBadHeader(w) => f"header: {w}"
        _ => jwt.error_text(e)
    end
end

>> classify(jwt.JwtExpired("JWT has expired")) == "expired: JWT has expired"
>> classify(jwt.JwtBadHeader("alg `none` is rejected")) == "header: alg `none` is rejected"
>> classify(jwt.JwtBadSig("JWT signature verification failed")) == "forged: JWT signature verification failed"
```

3. Audience list and `nbf` check with `HS384`:
```
use jwt

rule check_aud_and_nbf(now_sec Int) Text
    claims = json.Map({"sub": json.Text("u9"), "aud": json.List([json.Text("web"), json.Text("mobile")]), "nbf": json.Int(1000)})
    sec = Bytes("key")
    tok = jwt.encode(jwt.JwtHS384, claims, sec).or("")
    o = jwt.with_audience(jwt.with_algs(jwt.options(), [jwt.JwtHS384]), "mobile")
    when jwt.verify(tok, sec, now_sec, o)
        Fail(e) => jwt.error_text(e)
        Pass(t) => jwt.claim_text(t, "sub").or("")
    end
end

>> check_aud_and_nbf(999) == "not yet valid: JWT is not valid yet (`nbf`)"
>> check_aud_and_nbf(1000) == "u9"
```

4. Custom header (`kid`) with `HS512` and `decode_unverified`:
```
use jwt

rule inspect_unverified() Text
    claims = json.Map({"sub": json.Text("u1"), "admin": json.Bool(true)})
    tok = jwt.encode_with_header(jwt.JwtHS512, {"kid": json.Text("k1")}, claims, Bytes("sec")).or("")
    when jwt.decode_unverified(tok)
        Fail(e) => jwt.error_text(e)
        Pass(t) =>
            kid = ""
            when t.header.get("kid")
                Hold(kv) => kid = kv.as_text.or("")
                Absent => _ = 0
            end
            adm = jwt.claim_bool(t, "admin").or(false)
            f"{jwt.alg_name(t.alg)} kid={kid} admin={adm}"
    end
end

>> inspect_unverified() == "HS512 kid=k1 admin=true"
```
