#!/bin/sh
# no-x509.sh NM LIBRARY: fails if the built library holds certificate code, or if it can't be read.
set -eu
names=$("$1" "$2")
echo "$names" | grep -q ' T mbedtls_ssl_handshake$' || { echo "no TLS in $2: wrong file?"; exit 1; }
# psa_to_pk_ecdsa_errors is a table of error numbers that every build has; the address checker marks it once more.
found=$(echo "$names" | grep -iE 'x509|pkcs7|asn1|pem_|mbedtls_pk_|ecdsa' | grep -vE ' (__odr_asan_gen_)?psa_to_pk_ecdsa_errors$' || true)
[ -z "$found" ] || { echo "certificate code in $2:"; echo "$found"; exit 1; }
echo "no certificate code in $2"
