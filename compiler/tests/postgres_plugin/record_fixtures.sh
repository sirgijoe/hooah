#!/bin/sh
# Re-records the real conversations in plugins/postgres/tests/fixtures.hua: starts a throwaway PostgreSQL server (pg_up.sh), puts the
# logging proxy (record_proxy.py) in front of it, runs the recorded scenarios of plugins/postgres/tests/real_pg.hua through the proxy
# (one connection each, fixed SCRAM nonce) and turns the logs into Hooah constants with gen_fixtures.py. Needs python3 and a PostgreSQL
# server; it is a developer tool, run.sh does not need it. Run from the repo root: sh compiler/tests/postgres_plugin/record_fixtures.sh
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 2
HERE=compiler/tests/postgres_plugin
export HUA_PLUGIN_ROOT="$ROOT/plugins"
. "$HERE/pg_up.sh"
T=$(mktemp -d); PROXY=""
cleanup() { [ -n "$PROXY" ] && kill "$PROXY" 2>/dev/null; pg_down; rm -rf "$T"; }
trap cleanup EXIT
pg_up "$T" || { echo "cannot start a server: $PG_WHY"; exit 1; }
PP=$((PG_PORT + 1))
python3 -I "$HERE/record_proxy.py" "$PP" "$PG_PORT" "$T/rec" & PROXY=$!
sleep 1
./hua.sh build plugins/postgres/tests/real_pg.hua -o "$T/real_pg" >/dev/null 2>&1 || { echo "build failed"; exit 1; }
n=0; NAMES=""
rec() {  # rec <fixture name> <scenario> <user> <password> <tls> <database> [sqlstate]
  n=$((n + 1)); NAMES="$NAMES $1"
  "$T/real_pg" "$2" 127.0.0.1 "$PP" "$3" "$4" "$5" - "$6" $7 || echo "scenario $1 failed"
}
rec LOGIN_TRUST login u_trust x off postgres
rec LOGIN_MD5 login u_md5 md5pw off postgres
rec LOGIN_SCRAM login u_scram scrampw off postgres
rec LOGIN_CLEAR login u_clear clearpw off postgres
rec FAIL_MD5 login_fail u_md5 wrong off postgres 28P01
rec FAIL_SCRAM login_fail u_scram wrong off postgres 28P01
rec FAIL_CLEAR login_fail u_clear wrong off postgres 28P01
rec FAIL_NOUSER login_fail nobody x off postgres 28000
rec FAIL_NODB login_fail u_trust x off nodb 3D000
rec TYPES types u_trust x off postgres
rec PARAMS params u_trust x off postgres
rec ERRORS errors u_trust x off postgres
rec TX tx u_trust x off postgres
rec SCRIPT script u_trust x off postgres
rec MISC misc u_trust x off postgres
"$PG_BIN/psql" -h "$T" -p "$PG_PORT" -U postgres -d postgres -q -c "ALTER SYSTEM SET ssl = off" -c "SELECT pg_reload_conf()" >/dev/null
sleep 1
rec PREFER_N login u_trust x prefer postgres
sleep 1
python3 -I "$HERE/gen_fixtures.py" "$T/rec" $NAMES > plugins/postgres/tests/fixtures.hua && echo "wrote plugins/postgres/tests/fixtures.hua"
