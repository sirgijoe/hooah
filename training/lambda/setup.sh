#!/usr/bin/env bash
# One-time setup on Lambda H100 (Ubuntu x86_64): Unsloth venv, vLLM venv, and native C11 hua binary.
set -euo pipefail

ROOT="$HOME/hooah-train"
HUA_HOME="$HOME/hooah"
VENV="$ROOT/venv"
VENV_VLLM="$ROOT/venv-vllm"
UNSLOTH_SPEC="${UNSLOTH_SPEC:-unsloth>=2026.11.12}"
VLLM_SPEC="${VLLM_SPEC:-vllm>=0.17.0}"
mkdir -p "$ROOT/data" "$ROOT/out" "$ROOT/logs" "$ROOT/results" "$HUA_HOME/bin"

nvidia-smi -L >/dev/null 2>&1 || { echo "ERROR: nvidia-smi failed." >&2; exit 1; }

need_pkgs=0
for t in cc cmake ninja; do command -v "$t" >/dev/null 2>&1 || need_pkgs=1; done
python3 -c "import venv, ensurepip" >/dev/null 2>&1 || need_pkgs=1
if [ "$need_pkgs" = 1 ]; then
  echo "Installing system packages (build-essential cmake ninja-build curl python3-venv python3-dev)..."
  sudo apt-get update -y
  sudo DEBIAN_FRONTEND=noninteractive apt-get install -y build-essential cmake ninja-build curl python3-venv python3-dev
fi

# Build native Linux hua compiler straight from self-hosted C11 seed (hua.c) + hua_rt.c
echo "Building native Linux hua binary..."
cc -O2 -std=c11 -I"$HUA_HOME/compiler/runtime" "$HUA_HOME/build/bootstrap/hua.c" "$HUA_HOME/compiler/runtime/hua_rt.c" -lm -o "$HUA_HOME/bin/hua"
"$HUA_HOME/bin/hua" build "$HUA_HOME/compiler/src/main.hua" "$HUA_HOME/build/bootstrap/gen_linux.c"
cc -O2 -std=c11 -I"$HUA_HOME/compiler/runtime" "$HUA_HOME/build/bootstrap/gen_linux.c" "$HUA_HOME/compiler/runtime/hua_rt.c" -lm -o "$HUA_HOME/bin/hua"
if [ -f "$HUA_HOME/compiler/tests/capabilities.hua" ]; then
  "$HUA_HOME/bin/hua" test "$HUA_HOME/compiler/tests/capabilities.hua" /tmp/cap.c
  cc -O2 -std=c11 -I"$HUA_HOME/compiler/runtime" /tmp/cap.c "$HUA_HOME/compiler/runtime/hua_rt.c" -lm -o /tmp/cap_test
  /tmp/cap_test
fi

mkvenv() { [ -x "$1/bin/python" ] || python3 -m venv "$1"; }

mkvenv "$VENV"
"$VENV/bin/python" -m pip install --upgrade pip uv
"$VENV/bin/python" -m pip install --upgrade "$UNSLOTH_SPEC" unsloth_zoo trl "datasets>=3.4.1,<5"

mkvenv "$VENV_VLLM"
"$VENV_VLLM/bin/python" -m pip install --upgrade pip uv
"$VENV_VLLM/bin/python" -m uv pip install --python "$VENV_VLLM/bin/python" "$VLLM_SPEC" --torch-backend auto

for v in "$VENV" "$VENV_VLLM"; do
  if "$v/bin/python" -m pip show torchaudio >/dev/null 2>&1 && ! "$v/bin/python" -c "import torchaudio" >/dev/null 2>&1; then
    "$v/bin/python" -m pip uninstall -y torchaudio
  fi
done

"$VENV_VLLM/bin/vllm" --version >/dev/null
"$VENV/bin/python" - <<'PY'
import torch, importlib.metadata as md
assert torch.cuda.is_available(), "CUDA unavailable"
for pkg in ("torch", "transformers", "trl", "peft", "unsloth"):
    print(f"{pkg:13s} {md.version(pkg)}")
p = torch.cuda.get_device_properties(0)
print(f"GPU           {p.name} ({p.total_memory / 1e9:.1f} GB)")
PY
echo "Setup complete. Start jobs with training/lambda/start.ps1."
