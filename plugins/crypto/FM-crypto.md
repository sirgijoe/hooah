# FM-crypto

`use crypto` stores passwords (scrypt) and checks signatures with a public key (RSA, ECDSA, Ed25519). It does not sign, and it reads no private key.

- **Passwords:** `crypto.hash_password(rng, password)` -> `Text fails crypto.Error`: the text to store, `$scrypt$ln=17,r=8,p=1$<salt>$<key>` (88 characters). `rng` is `sys.random` (`rand.Source`; `rand.fake(seed)` in tests); it gives the salt, so the same password gives another text each time. `crypto.verify_password(password, stored)` -> `Bool fails Error`: `false` is the wrong password, a `Fail` says that `stored` is damaged or not ours.
- Each of the two takes 128 MiB of memory while it runs and about 0.2 s, on purpose: a server should limit how many run at once. A password has at most 4096 bytes (`crypto.MAX_PASSWORD`); it is taken byte for byte, so `é` typed in two different Unicode forms is two passwords.
- `crypto.scrypt(password Bytes, salt Bytes, ln, r, p, len)` -> `Bytes fails Error`: scrypt itself (RFC 7914, N = 2^ln), `len` 1 to 1024. Bounds, for a stored text too: `ln` 1 to 20, `r` 1 to 32, `p` 1 to 16, at most 256 MiB and 4 times the work of the default; over them is `TooCostly`, before any work is done.
- **RSA and ECDSA:** `crypto.verify_signature(scheme, digest, key_pem Text, msg Bytes, sig Bytes)` -> `Bool fails Error`. `msg` is the message, not its digest. `digest`: `crypto.Sha256`, `Sha384`, `Sha512`. `scheme`: `crypto.RsaPkcs1`, `crypto.RsaPss` (salt as long as the digest, as JWT has it; another length is `false`), `crypto.P256Raw`, `P256Der`, `P384Raw`, `P384Der`. `Der` is what openssl writes, `Raw` is r and s one after the other (JWT, WebCrypto): you say which, it is not guessed.
- JWT names: RS256 = `RsaPkcs1` + `Sha256`, PS256 = `RsaPss` + `Sha256`, ES256 = `P256Raw` + `Sha256`, ES384 = `P384Raw` + `Sha384`. Take the scheme from your own settings, never from the token.
- `key_pem` is PEM text: `-----BEGIN PUBLIC KEY-----` or the older `-----BEGIN RSA PUBLIC KEY-----`. RSA keys have 2048 to 4096 bits. A certificate is not a key: take its key out first (`openssl x509 -pubkey -noout`).
- **Ed25519:** `crypto.verify_ed25519(key_pem Text, msg Bytes, sig Bytes)` -> `Bool fails Error`, and `crypto.verify_ed25519_raw(key Bytes, msg Bytes, sig Bytes)` with the 32 bytes of the key (Discord gives them in hex: `hex.decode`). Keys of small order (for which a signature can fit many messages) are `BadKey`, and an S that is not below the group order is `false`. The check is the one with the cofactor, so a signature made to be odd can be right here and wrong in another library; ordinary ones are the same everywhere.
- A signature that does not fit, of any length or shape, is `false`. A `Fail` is about the key: handle it, do not `.or(true)`.
- **`crypto.Error`:** `BadKey(why)` (no usable public key), `WrongKey(why)` (a key of another type or curve), `BadHash(why)` (not a text of `hash_password`), `TooCostly(why)`, `BadInput(why)` (a password, salt or length outside the limits), `CryptoFailed(why)` (no memory).
- No fake is needed: everything is a plain calculation.
- **Size:** RSA and ECDSA use the Mbed TLS of the `tls` plugin, so the first build compiles that too (about 30 s, then cached). On Linux that makes the program about 0.8 MB larger, on Windows less. The plugin needs only `rand`; it opens no socket and no file. scrypt and signatures were not audited by anyone outside.

```
use crypto

rule login(password Text, stored Text) Bool
    crypto.verify_password(password, stored).or(false)
end

// a webhook signed like Discord's: the time stamp and the body, the key and the signature in hex
rule from_discord(key_hex Text, stamp Text, body Text, sig_hex Text) Bool
    key = hex.decode(key_hex).or(Bytes(""))
    sig = hex.decode(sig_hex).or(Bytes(""))
    crypto.verify_ed25519_raw(key, Bytes(stamp + body), sig).or(false)
end

rule main(sys) fails Text
    stored = crypto.hash_password(sys.random, "correct horse").or_err("not hashed")?
    sys.print(login("correct horse", stored))
    Pass(Nothing)
end

>> login("x", "not a hash") == false
>> from_discord("00", "1", "{}", "00") == false
```
