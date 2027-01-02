#!/bin/sh
# Makes the throwaway certificates of the tls plugin tests (plugins/tls/tests/fixtures.hua) with openssl. Run: sh gen_fixtures.sh <out folder>
# Everything here is made for tests only: the keys are public in the repository and trust nothing. Run again to renew them (the leaf
# certificates last 100 years; the `expired` one ended in 2020).
set -e
O=${1:?usage: gen_fixtures.sh <out folder>}; mkdir -p "$O"; cd "$O"
mkca() {  # mkca <name>
  openssl ecparam -name prime256v1 -genkey -noout -out $1.key 2>/dev/null
  openssl req -new -x509 -key $1.key -subj "/CN=Hooah TLS test CA $1" -days 36500 -sha256 \
    -addext "basicConstraints=critical,CA:TRUE" -addext "keyUsage=critical,keyCertSign,cRLSign" -out $1.pem 2>/dev/null
}
mkleaf() {  # mkleaf <name> <ca> <keytype ec|rsa> <days or "expired"> [subjectAltName]
  if [ "$3" = rsa ]; then openssl genrsa -out $1.key 2048 2>/dev/null; else openssl ecparam -name prime256v1 -genkey -noout -out $1.key 2>/dev/null; fi
  openssl req -new -key $1.key -subj "/CN=example.test" -out $1.csr 2>/dev/null
  printf 'subjectAltName=%s\nbasicConstraints=CA:FALSE\nkeyUsage=digitalSignature,keyEncipherment\nextendedKeyUsage=%s\n' "${5:-DNS:example.test,DNS:localhost,IP:127.0.0.1}" "${6:-serverAuth}" > $1.ext
  if [ "$4" = expired ]; then
    mkdir -p ca_$1; : > ca_$1/index.txt; echo 01 > ca_$1/serial
    printf '[ca]\ndefault_ca=c\n[c]\ndatabase=ca_%s/index.txt\nnew_certs_dir=ca_%s\nserial=ca_%s/serial\ndefault_md=sha256\npolicy=p\ncopy_extensions=none\n[p]\ncommonName=supplied\n' $1 $1 $1 > ca_$1/cnf
    openssl ca -batch -config ca_$1/cnf -cert $2.pem -keyfile $2.key -in $1.csr -extfile $1.ext -startdate 20190101000000Z -enddate 20200101000000Z -notext -out $1.pem 2>/dev/null
  else
    openssl x509 -req -in $1.csr -CA $2.pem -CAkey $2.key -CAcreateserial -days $4 -sha256 -extfile $1.ext -out $1.pem 2>/dev/null
  fi
}
mkca ca; mkca other
mkleaf ec ca ec 36500; mkleaf rsa ca rsa 36500; mkleaf expired ca ec expired; mkleaf rogue other ec 36500; mkleaf named ca ec 36500 DNS:only.example; mkleaf wild ca ec 36500 'DNS:*.example.test'
mkleaf clientonly ca ec 36500 '' clientAuth
