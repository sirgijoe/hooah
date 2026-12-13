#!/bin/sh
# usage: sh tools/ship_plugins.sh <repo root> : re-pin every plugin under plugins/ and rewrite plugins/CHECKED.json.
# The work is tools/ship_plugins.hua (no python3; on Windows run: hua.cmd run tools\ship_plugins.hua -- <repo root>).
ROOT=$(cd "$(dirname "$0")/.." && pwd)
exec "$ROOT/hua.sh" run "$ROOT/tools/ship_plugins.hua" -- "$(cd "$1" && pwd)"
