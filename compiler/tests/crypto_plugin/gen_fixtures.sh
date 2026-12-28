#!/bin/sh
# Makes throwaway keys and signatures for the crypto plugin tests with openssl:  sh gen_fixtures.sh <out folder> [<fixtures.hua to write>]
# <folder>/<key>.pem are public keys, <folder>/<scheme>-<digest>.sig signatures of <folder>/msg.bin. run.sh makes fresh ones each time; the
# second argument writes plugins/crypto/tests/fixtures.hua (public keys and signatures only, no private key).
set -e
O=${1:?usage: gen_fixtures.sh <out folder> [<fixtures.hua>]}; HUAOUT=${2:-}; mkdir -p "$O"
printf 'Hooah signs nothing, it checks: \001\377\000 end' > "$O/msg.bin"
for b in 1024 2048 4096; do openssl genrsa -out "$O/rsa$b.key" $b 2>/dev/null; openssl rsa -in "$O/rsa$b.key" -pubout -out "$O/rsa$b.pem" 2>/dev/null; done
openssl rsa -in "$O/rsa2048.key" -RSAPublicKey_out -out "$O/rsa2048old.pem" 2>/dev/null
for c in p256:prime256v1 p384:secp384r1 p521:secp521r1 k256:secp256k1; do
  openssl ecparam -name ${c#*:} -genkey -noout -out "$O/${c%%:*}.key" 2>/dev/null; openssl ec -in "$O/${c%%:*}.key" -pubout -out "$O/${c%%:*}.pem" 2>/dev/null
done
openssl genpkey -algorithm ed25519 -out "$O/ed25519.key" 2>/dev/null; openssl pkey -in "$O/ed25519.key" -pubout -out "$O/ed25519.pem" 2>/dev/null
raw() {   # raw <der file> <hex digits a number> : r and s of an ECDSA signature, one after the other
  openssl asn1parse -inform DER -in "$1" | sed -n 's/.*INTEGER *://p' | while read -r h; do
    while [ ${#h} -lt "$2" ]; do h="0$h"; done; printf '%s' "$h"; done | sed 's/../\\\\x&/g' | xargs printf '%b'
}
for d in 256 384 512; do
  for b in 2048 4096; do
    s=""; [ $b = 4096 ] && s=4096
    openssl dgst -sha$d -sign "$O/rsa$b.key" -out "$O/pkcs1$s-$d.sig" "$O/msg.bin"
    openssl dgst -sha$d -sign "$O/rsa$b.key" -sigopt rsa_padding_mode:pss -sigopt rsa_pss_saltlen:-1 -out "$O/pss$s-$d.sig" "$O/msg.bin"
  done
  for c in p256:64 p384:96; do
    openssl dgst -sha$d -sign "$O/${c%%:*}.key" -out "$O/${c%%:*}der-$d.sig" "$O/msg.bin"
    raw "$O/${c%%:*}der-$d.sig" ${c#*:} > "$O/${c%%:*}raw-$d.sig"
  done
done
openssl dgst -sha256 -sign "$O/rsa2048.key" -sigopt rsa_padding_mode:pss -sigopt rsa_pss_saltlen:20 -out "$O/psssalt20-256.sig" "$O/msg.bin"
openssl dgst -sha256 -sign "$O/rsa1024.key" -out "$O/short-256.sig" "$O/msg.bin"
openssl pkeyutl -sign -rawin -inkey "$O/ed25519.key" -in "$O/msg.bin" -out "$O/ed25519.sig"
if [ -n "$HUAOUT" ]; then
  b64() { openssl base64 -A -in "$1"; }
  { echo "// Public keys and signatures for the crypto tests, made by compiler/tests/crypto_plugin/gen_fixtures.sh with openssl. The private keys were"
    echo "// thrown away. Everything is base64: of the PEM text, of the signature, of the message."
    echo "MSG = \"$(b64 "$O/msg.bin")\""; echo; echo "KEYS = {"
    n=""; for k in rsa1024 rsa2048 rsa2048old p256 p384 p521 k256 ed25519; do [ -n "$n" ] && echo ","; printf '    "%s": "%s"' $k "$(b64 "$O/$k.pem")"; n=1; done; echo; echo "}"; echo; echo "SIGS = {"
    n=""; for f in pkcs1 pss p256raw p256der p384raw p384der; do for d in 256 384 512; do [ -n "$n" ] && echo ","; printf '    "%s-%s": "%s"' $f $d "$(b64 "$O/$f-$d.sig")"; n=1; done; done
    for f in psssalt20-256 short-256 ed25519; do echo ","; printf '    "%s": "%s"' $f "$(b64 "$O/$f.sig")"; done; echo; echo "}"; } > "$HUAOUT"
fi
rm -f "$O"/*.key
