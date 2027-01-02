#!/bin/sh
# The postgres plugin against a REAL PostgreSQL server (finish plan G2, X18). It starts a throwaway server in a temp folder on a random port
# (initdb + pg_ctl from an installed PostgreSQL; as root it runs the server as the `postgres` user), makes users for trust, cleartext, md5 and
# SCRAM-SHA-256 login, builds plugins/postgres/tests/real_pg.hua and checks: every login method, wrong passwords and unknown users
# (SQLSTATE 28P01 / 28000 / 3D000), typed values, parameters, errors and SQLSTATEs, transactions, scripts and notices, COPY refused, a 100000
# row result, 1 MB values, timeouts, limits, a backend killed from outside, and (when openssl exists) TLS with a throwaway certificate: encrypted
# session with the certificate verified, with checks off, a certificate that is not trusted, TLS required against a server without TLS,
# and TLS preferred falling back to plain text.
# The recorded-conversation unit tests (plugins/postgres/tests/*.hua, run by run_manifest) need no server and always run.
# Prints SKIP and exits 0 when no PostgreSQL server programs are installed or none can be started (set PG_BIN=<bin folder> to point at one).
# Run from the repo root after ./bootstrap.sh:  sh compiler/tests/postgres_plugin/run.sh
command -v timeout >/dev/null 2>&1 || timeout() { _s=$1; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$_s" "$@"; }   # macOS has no timeout
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 2
HERE=compiler/tests/postgres_plugin
export HUA_PLUGIN_ROOT="$ROOT/plugins"
. "$HERE/pg_up.sh"
T=$(mktemp -d); fail=0; passed=0
cleanup() { pg_down; rm -rf "$T"; }
trap cleanup EXIT INT TERM
bad() { echo "FAIL postgres_plugin: $1"; fail=1; }
if ! pg_up "$T"; then echo "SKIP postgres_plugin: $PG_WHY"; trap - EXIT; rm -rf "$T"; exit 0; fi
echo "note postgres_plugin: server $("$PG_BIN/postgres" --version 2>/dev/null | head -1) on 127.0.0.1:$PG_PORT, tls certificate: $([ "$PG_SSL" = 1 ] && echo yes || echo no)"
./hua.sh build plugins/postgres/tests/real_pg.hua -o "$T/real_pg" >"$T/build.out" 2>&1 || { bad "building real_pg failed: $(tail -3 "$T/build.out")"; exit 1; }
R="$T/real_pg"; H=127.0.0.1; P=$PG_PORT
# t <expected word> <scenario> <user> <password> <tls> <roots> <database> [sqlstate]: one run of real_pg
t() {
  want=$1; shift; sc=$1
  out=$(timeout 120 "$R" "$1" $H $P "$2" "$3" "$4" "$5" "$6" $7 2>&1)
  case "$out" in *"$want"*) passed=$((passed + 1)); echo "ok   $sc ($2, $4): $(echo "$out" | head -1 | cut -c1-110)";; *) bad "$sc as $2 ($4): wanted \"$want\", got: $(echo "$out" | head -2 | tr '\n' ' ')";; esac
}
# the four login methods, then every wrong password, an unknown user and an unknown database
t PASS login u_trust x off - postgres
t PASS login u_md5 md5pw off - postgres
t PASS login u_scram scrampw off - postgres
t PASS login_real u_scram scrampw off - postgres
t PASS login u_clear clearpw off - postgres
t "not sent" not_sent u_md5 md5pw off - postgres
t "not sent" not_sent u_clear clearpw off - postgres
t "refused with 28P01" login_fail u_md5 wrong off - postgres 28P01
t "refused with 28P01" login_fail u_scram wrong off - postgres 28P01
t "refused with 28P01" login_fail u_clear wrong off - postgres 28P01
t "refused with 28000" login_fail nobody x off - postgres 28000
t "refused with 3D000" login_fail u_trust x off - nodb 3D000
# everything a program does after logging in
for sc in types params errors tx script misc sqlstates big_values many_calls timeout limits killed big_rows; do
  t PASS $sc u_scram scrampw off - postgres
done
# TLS
if [ "$PG_SSL" = 1 ]; then
  t PASS tls_up u_ssl sslpw require insecure postgres
  t PASS tls_up u_ssl sslpw require "$T/srv.crt" postgres
  t PASS tls_up u_ssl sslpw prefer "$T/srv.crt" postgres
  t PASS tls_bad u_ssl sslpw require "$T/other.crt" postgres
  t PASS tls_bad u_ssl sslpw require - postgres
  t PASS types u_ssl sslpw require "$T/srv.crt" postgres
  t PASS big_rows u_ssl sslpw require "$T/srv.crt" postgres
  # the server without TLS: required fails, preferred falls back to plain text
  "$PG_BIN/psql" -h "$T" -p "$PG_PORT" -U postgres -d postgres -q -c "ALTER SYSTEM SET ssl = off" -c "SELECT pg_reload_conf()" >/dev/null 2>&1
  sleep 1
  t "TLS" tls_refused u_trust x require - postgres
  t PASS login u_trust x prefer - postgres
else
  echo "note postgres_plugin: openssl is not installed; the TLS checks against the real server are skipped"
fi
echo "postgres_plugin: $passed real-server checks passed"
if [ $fail = 0 ]; then echo "PASS postgres_plugin"; else echo "FAIL postgres_plugin"; exit 1; fi
