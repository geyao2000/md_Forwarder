#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BIN="$ROOT/build/md_forwarder"
CONFIG_FILE="${FORWARDER_CONFIG:-$ROOT/conf/forwarder.env}"

if [[ ! -x "$BIN" ]]; then
  echo "build first: cd $ROOT && cmake -S . -B build && cmake --build build -j" >&2
  exit 1
fi

# Load centralized config file first, then allow env var override.
if [[ -f "$CONFIG_FILE" ]]; then
  # shellcheck disable=SC1090
  source "$CONFIG_FILE"
fi

export GBOND_CFFEX_MD="${GBOND_CFFEX_MD:-exanic}"
export GBOND_CFFEX_EXANIC_DEV="${GBOND_CFFEX_EXANIC_DEV:-exanic0}"
export GBOND_CFFEX_EXANIC_PORT="${GBOND_CFFEX_EXANIC_PORT:-1}"
export MD_FORWARDER_SHM_NAME="${MD_FORWARDER_SHM_NAME:-/mdfwd_ring0}"
export MD_FORWARDER_CPU="${MD_FORWARDER_CPU:-1}"
export MD_FORWARDER_MLOCK="${MD_FORWARDER_MLOCK:-1}"
export MD_FORWARDER_TS_SAMPLE_INTERVAL="${MD_FORWARDER_TS_SAMPLE_INTERVAL:-5000}"
export MD_FORWARDER_RX_BATCH="${MD_FORWARDER_RX_BATCH:-64}"

LISTEN_HOST="${LISTEN_HOST:-0.0.0.0}"
LISTEN_PORT="${LISTEN_PORT:-23110}"

echo "config_file=$CONFIG_FILE"
echo "listen=${LISTEN_HOST}:${LISTEN_PORT}"
echo "md_mode=$GBOND_CFFEX_MD exanic=${GBOND_CFFEX_EXANIC_DEV}:${GBOND_CFFEX_EXANIC_PORT}"
echo "cpu=$MD_FORWARDER_CPU shm_name=$MD_FORWARDER_SHM_NAME"

exec "$BIN" "$LISTEN_HOST" "$LISTEN_PORT"
