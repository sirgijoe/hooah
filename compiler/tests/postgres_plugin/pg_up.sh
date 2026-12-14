# Sourced by run.sh and record_fixtures.sh: starts a throwaway PostgreSQL server in a temp folder.
# After `pg_up <dir>`: PG_PORT, PG_DIR, PG_BIN, PG_RUN (command prefix to run server tools as the right user), PG_SSL (1 when a TLS
# certificate was made) are set and users u_trust, u_md5 (md5pw), u_scram (scrampw), u_clear (clearpw), u_ssl (sslpw, TLS only), plus
# `postgres` (trust, local) exist. Returns 1 (with a one-line reason in PG_WHY) when no server can be started.
pg_find_bin() {
  if [ -n "$PG_BIN" ]; then   # an explicit choice is the only one tried
    [ -x "$PG_BIN/initdb" ] && [ -x "$PG_BIN/pg_ctl" ] && [ -x "$PG_BIN/postgres" ] && return 0
    return 1
  fi
  for d in $(ls -d /usr/lib/postgresql/*/bin /usr/pgsql-*/bin /usr/local/pgsql/bin /opt/homebrew/opt/postgresql*/bin /usr/local/opt/postgresql*/bin 2>/dev/null | sort -r); do
    [ -x "$d/initdb" ] && [ -x "$d/pg_ctl" ] && [ -x "$d/postgres" ] && { PG_BIN=$d; return 0; }
  done
  if command -v initdb >/dev/null 2>&1 && command -v pg_ctl >/dev/null 2>&1; then PG_BIN=$(dirname "$(command -v initdb)"); return 0; fi
  return 1
}
pg_up() {
  PG_DIR=$1; PG_SSL=0; PG_RUN=""; PG_WHY=""
  pg_find_bin || { PG_WHY="no PostgreSQL server programs found (install postgresql or set PG_BIN)"; return 1; }
  if [ "$(id -u)" = "0" ]; then
    id postgres >/dev/null 2>&1 || { PG_WHY="running as root and there is no postgres user to run the server as"; return 1; }
    command -v runuser >/dev/null 2>&1 || { PG_WHY="running as root and runuser is missing"; return 1; }
    PG_RUN="runuser -u postgres --"; chown postgres "$PG_DIR"; chmod 755 "$PG_DIR"
  fi
  $PG_RUN "$PG_BIN/initdb" -D "$PG_DIR/data" -A trust -U postgres -E UTF8 --locale=C >"$PG_DIR/initdb.log" 2>&1 \
    || { PG_WHY="initdb failed: $(tail -1 "$PG_DIR/initdb.log")"; return 1; }
  if command -v openssl >/dev/null 2>&1; then
    ( cd "$PG_DIR" && openssl req -x509 -newkey rsa:2048 -nodes -keyout srv.key -out srv.crt -days 3 -subj "/CN=localhost" \
        -addext "subjectAltName=DNS:localhost,IP:127.0.0.1" >/dev/null 2>&1 &&
      openssl req -x509 -newkey rsa:2048 -nodes -keyout other.key -out other.crt -days 3 -subj "/CN=other.example" \
        -addext "subjectAltName=DNS:other.example" >/dev/null 2>&1 ) && PG_SSL=1
    [ -n "$PG_RUN" ] && chown postgres "$PG_DIR"/*.key "$PG_DIR"/*.crt 2>/dev/null
    chmod 600 "$PG_DIR"/*.key 2>/dev/null
  fi
  i=0; started=0
  while [ $i -lt 8 ]; do
    PG_PORT=$((20000 + ($$ + i * 7919 + $(date +%s)) % 30000))
    {
      echo "listen_addresses='127.0.0.1'"; echo "port=$PG_PORT"; echo "unix_socket_directories='$PG_DIR'"
      echo "max_connections=40"; echo "fsync=off"; echo "log_min_messages=fatal"
      [ "$PG_SSL" = 1 ] && { echo "ssl=on"; echo "ssl_cert_file='$PG_DIR/srv.crt'"; echo "ssl_key_file='$PG_DIR/srv.key'"; }
    } > "$PG_DIR/data/postgresql.auto.conf"
    cat > "$PG_DIR/data/pg_hba.conf" <<HBA
local all all trust
host all postgres 127.0.0.1/32 trust
host all u_trust 127.0.0.1/32 trust
host all u_md5 127.0.0.1/32 md5
host all u_scram 127.0.0.1/32 scram-sha-256
host all u_clear 127.0.0.1/32 password
hostssl all u_ssl 127.0.0.1/32 scram-sha-256
host all u_plain 127.0.0.1/32 scram-sha-256
HBA
    if $PG_RUN "$PG_BIN/pg_ctl" -D "$PG_DIR/data" -l "$PG_DIR/server.log" -w -t 30 start >/dev/null 2>&1; then started=1; break; fi
    i=$((i + 1))
  done
  [ $started = 1 ] || { PG_WHY="the server did not start: $(tail -2 "$PG_DIR/server.log" 2>/dev/null | tr '\n' ' ')"; return 1; }
  PSQL="$PG_BIN/psql"
  [ -x "$PSQL" ] || PSQL=$(command -v psql)
  [ -x "$PSQL" ] || { PG_WHY="psql is missing"; pg_down; return 1; }
  "$PSQL" -h "$PG_DIR" -p "$PG_PORT" -U postgres -d postgres -q -v ON_ERROR_STOP=1 >/dev/null <<SQL || { PG_WHY="creating the test roles failed"; pg_down; return 1; }
SET password_encryption='md5'; CREATE ROLE u_md5 LOGIN PASSWORD 'md5pw';
SET password_encryption='scram-sha-256'; CREATE ROLE u_scram LOGIN PASSWORD 'scrampw'; CREATE ROLE u_ssl LOGIN PASSWORD 'sslpw';
CREATE ROLE u_plain LOGIN PASSWORD 'plainpw'; CREATE ROLE u_clear LOGIN PASSWORD 'clearpw'; CREATE ROLE u_trust LOGIN;
SQL
  return 0
}
pg_down() { [ -n "$PG_DIR" ] && $PG_RUN "$PG_BIN/pg_ctl" -D "$PG_DIR/data" -m immediate -w stop >/dev/null 2>&1; }
