#!/usr/bin/env bash
# Background job wrapper on H100: bash ~/training/job.sh <train|serve|status|stop> ...
set -u
ROOT="$HOME/hooah-train"
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
CUR="$ROOT/CURRENT_JOB"
DONE="$ROOT/CURRENT_JOB.done"
LOGS="$ROOT/logs"
mkdir -p "$LOGS" "$ROOT/results" "$ROOT/out" "$ROOT/data"

sub="${1:-}"
[ $# -gt 0 ] && shift

job_running() {
  [ -f "$CUR" ] && [ ! -f "$DONE" ] || return 1
  local pid
  pid="$(sed -n 's/^pid: //p' "$CUR" | head -1)"
  [ -n "$pid" ] && kill -0 "$pid" 2>/dev/null
}

case "$sub" in
  status) exec bash "$HERE/run.sh" status ;;
  stop)
    if [ "${1:-}" = vllm ] || [ "${1:-}" = server ]; then
      bash "$HERE/run.sh" stop-server
      exit 0
    fi
    if ! job_running; then echo "No job is running."; exit 0; fi
    pid="$(sed -n 's/^pid: //p' "$CUR" | head -1)"
    kill -TERM -- "-$pid" 2>/dev/null || kill -TERM "$pid" 2>/dev/null || true
    sleep 2
    kill -KILL -- "-$pid" 2>/dev/null || true
    [ -f "$DONE" ] || printf 'exit_code=143\nfinished: %s (stopped)\n' "$(date '+%Y-%m-%d %H:%M:%S')" >"$DONE"
    exit 0
    ;;
  train | serve) ;;
  *) echo "usage: job.sh <train|serve|status|stop> ..."; exit 2 ;;
esac

if job_running; then
  echo "A job is already running:" >&2
  cat "$CUR" >&2
  exit 3
fi

if [ -z "${HOOAH_JOB_SESSION:-}" ]; then
  export HOOAH_JOB_SESSION=1
  exec setsid bash "$0" "$sub" "$@"
fi

ts="$(date +%Y%m%d-%H%M%S)"
LOG="$LOGS/$ts-$sub.log"
export HOOAH_LOG="$LOG" HOOAH_ROOT="$ROOT" HOOAH_DATA="$ROOT/data" HOOAH_OUT="$ROOT/out" HOOAH_RESULTS="$ROOT/results"
: >"$LOG"
rm -f "$DONE"
{
  echo "job: $sub $*"
  echo "started: $(date '+%Y-%m-%d %H:%M:%S')"
  echo "pid: $$"
  echo "log: $LOG"
} >"$CUR"

finish() {
  local rc=$?
  trap - EXIT TERM INT HUP
  printf 'exit_code=%s\nfinished: %s\n' "$rc" "$(date '+%Y-%m-%d %H:%M:%S')" >"$DONE"
  echo "== job ended with exit code $rc  $(date '+%H:%M:%S') ==" >>"$LOG"
}
trap finish EXIT TERM INT HUP
bash "$HERE/run.sh" "$sub" "$@" >>"$LOG" 2>&1
