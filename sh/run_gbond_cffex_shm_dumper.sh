#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BIN="$ROOT/build/shm_dumper"
CONFIG_FILE="${FORWARDER_CONFIG:-$ROOT/conf/forwarder.env}"

if [[ ! -x "$BIN" ]]; then
  echo "build first: cd $ROOT && cmake -S . -B build && cmake --build build -j" >&2
  exit 1
fi

if [[ -f "$CONFIG_FILE" ]]; then
  # shellcheck disable=SC1090
  source "$CONFIG_FILE"
fi

SHM_NAME="${MD_FORWARDER_SHM_NAME:-/mdfwd_ring0}"
DUMPER_OUTPUT_DIR="${DUMPER_OUTPUT_DIR:-$ROOT/dump}"
DUMPER_OUTPUT_FILE="${DUMPER_OUTPUT_FILE:-}"
DUMPER_APPEND="${DUMPER_APPEND:-0}"

mkdir -p "$DUMPER_OUTPUT_DIR"
if [[ -z "$DUMPER_OUTPUT_FILE" ]]; then
  DUMPER_OUTPUT_FILE="$DUMPER_OUTPUT_DIR/mdfwd_$(date +%Y%m%d_%H%M%S).bin"
fi

echo "shm_name=$SHM_NAME"
echo "output=$DUMPER_OUTPUT_FILE append=$DUMPER_APPEND"

exec "$BIN" "$SHM_NAME" "$DUMPER_OUTPUT_FILE" "$DUMPER_APPEND"

