#!/usr/bin/env bash
# Remote job executor for Hooah on Lambda H100.
set -u
ROOT="$HOME/hooah-train"
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
DATA="$ROOT/data"
OUT="$ROOT/out"
RES="$ROOT/results"
LOGS="$ROOT/logs"
PY="$ROOT/venv/bin/python"
VLLM_BIN="$ROOT/venv-vllm/bin/vllm"
PORT=8000
URL="http://127.0.0.1:$PORT/v1"
VLLM_PID="$ROOT/vllm.pid"
mkdir -p "$LOGS" "$OUT" "$RES" "$DATA"

die() { echo "ERROR: $*" >&2; exit 1; }
server_up() { curl -sf --max-time 5 "$URL/models" >/dev/null 2>&1; }

server_stop() {
  local pid=""
  [ -f "$VLLM_PID" ] && pid="$(cat "$VLLM_PID" 2>/dev/null || true)"
  if [ -n "$pid" ] && kill -0 "$pid" 2>/dev/null; then
    kill -TERM -- "-$pid" 2>/dev/null || kill -TERM "$pid" 2>/dev/null || true
    sleep 2
    kill -KILL -- "-$pid" 2>/dev/null || true
  fi
  pkill -f "vllm serve $OUT/" 2>/dev/null || true
  rm -f "$VLLM_PID"
}

cmd_train() {
  [ $# -ge 3 ] || die "usage: train <name> <4b|9b|27b> <data_file> [extra train.py flags]"
  local name="$1" size="$2" file="$3"
  shift 3
  local data="$file"
  case "$data" in /*) ;; *) data="$DATA/$file" ;; esac
  [ -f "$data" ] || die "data file not found: $data"
  server_stop
  echo "== train $name ($size) on $data  $(date '+%H:%M:%S') =="
  "$PY" "$HERE/train.py" --model "$size" --data "$data" --name "$name" --gguf q4_k_m "$@"
}

cmd_serve() {
  [ $# -eq 1 ] || die "usage: serve <name>"
  local name="$1" dir="$OUT/$1/merged16"
  ls "$dir"/*.safetensors >/dev/null 2>&1 || die "no merged16 weights in $dir"
  server_stop
  local log="$RES/vllm-$name.log"
  nohup setsid "$VLLM_BIN" serve "$dir" --served-model-name "$name" \
    --host 127.0.0.1 --port "$PORT" --max-model-len "${VLLM_MAX_LEN:-32768}" \
    --gpu-memory-utilization "${VLLM_GPU_UTIL:-0.85}" \
    --default-chat-template-kwargs '{"enable_thinking": false}' \
    --trust-remote-code >"$log" 2>&1 </dev/null &
  echo "$!" >"$VLLM_PID"
  for _ in $(seq 1 120); do
    if server_up; then echo "vLLM ready on $URL ($name)"; return 0; fi
    sleep 5
  done
  tail -n 30 "$log" >&2
  die "vLLM did not start in time"
}

cmd_status() {
  echo "== job =="
  [ -f "$ROOT/CURRENT_JOB" ] && cat "$ROOT/CURRENT_JOB" || echo "(no CURRENT_JOB)"
  [ -f "$ROOT/CURRENT_JOB.done" ] && { echo "-- done --"; cat "$ROOT/CURRENT_JOB.done"; }
  local log
  log="$(ls -t "$LOGS"/* 2>/dev/null | head -1)"
  [ -n "$log" ] && [ -f "$log" ] && { echo "== tail $log =="; tail -n 20 "$log"; }
  echo "== vLLM =="
  server_up && echo "up on $URL" || echo "not running"
  echo "== GPU =="
  nvidia-smi --query-gpu=name,utilization.gpu,memory.used,memory.total --format=csv,noheader 2>/dev/null || true
}

sub="${1:-}"
[ $# -gt 0 ] && shift
case "$sub" in
  status) cmd_status ;;
  stop-server) server_stop ;;
  train) cmd_train "$@" ;;
  serve) cmd_serve "$@" ;;
  *) die "unknown subcommand: $sub" ;;
esac
