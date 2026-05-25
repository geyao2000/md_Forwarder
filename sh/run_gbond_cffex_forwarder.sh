#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BIN="$ROOT/build/udp_forwarder"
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

export GBOND_CFFEX_MD="${GBOND_CFFEX_MD:-udp}"
export GBOND_CFFEX_EXANIC_DEV="${GBOND_CFFEX_EXANIC_DEV:-exanic0}"
export GBOND_CFFEX_EXANIC_PORT="${GBOND_CFFEX_EXANIC_PORT:-1}"

export GBOND_CFFEX_MCAST_GROUP="${GBOND_CFFEX_MCAST_GROUP:-${UDP_FORWARDER_MCAST_GROUP:-232.48.0.21}}"
export GBOND_CFFEX_MCAST_IFACE="${GBOND_CFFEX_MCAST_IFACE:-${UDP_FORWARDER_MCAST_IFACE:-10.220.12.136}}"
export MD_FORWARDER_SHM_ENABLE="${MD_FORWARDER_SHM_ENABLE:-0}"
export MD_FORWARDER_SHM_NAME="${MD_FORWARDER_SHM_NAME:-/mdfwd_ring0}"

LISTEN_HOST="${LISTEN_HOST:-0.0.0.0}"
LISTEN_PORT="${LISTEN_PORT:-23110}"

# Required: trade subscriber endpoint
TRADE_HOST="${TRADE_HOST:-127.0.0.1}"
TRADE_PORT="${TRADE_PORT:-10001}"

# Optional: dump and remote subscriber endpoints
DUMP_HOST="${DUMP_HOST:-}"
DUMP_PORT="${DUMP_PORT:-}"
REMOTE_HOST="${REMOTE_HOST:-}"
REMOTE_PORT="${REMOTE_PORT:-}"

echo "config_file=$CONFIG_FILE"
echo "listen=${LISTEN_HOST}:${LISTEN_PORT} trade=${TRADE_HOST}:${TRADE_PORT}"
if [[ -n "$DUMP_HOST" && -n "$DUMP_PORT" ]]; then
  echo "dump=${DUMP_HOST}:${DUMP_PORT}"
fi
if [[ -n "$REMOTE_HOST" && -n "$REMOTE_PORT" ]]; then
  echo "remote=${REMOTE_HOST}:${REMOTE_PORT}"
fi
echo "md_mode=$GBOND_CFFEX_MD exanic=${GBOND_CFFEX_EXANIC_DEV}:${GBOND_CFFEX_EXANIC_PORT}"
echo "mcast_group=$GBOND_CFFEX_MCAST_GROUP mcast_iface=$GBOND_CFFEX_MCAST_IFACE"
echo "shm_enable=$MD_FORWARDER_SHM_ENABLE shm_name=$MD_FORWARDER_SHM_NAME"

args=("$LISTEN_HOST" "$LISTEN_PORT" "$TRADE_HOST" "$TRADE_PORT")
if [[ -n "$DUMP_HOST" && -n "$DUMP_PORT" ]]; then
  args+=("$DUMP_HOST" "$DUMP_PORT")
fi
if [[ -n "$REMOTE_HOST" && -n "$REMOTE_PORT" ]]; then
  if [[ ${#args[@]} -eq 4 ]]; then
    echo "REMOTE_* requires DUMP_* to be set first (argument order: trade, dump, remote)" >&2
    exit 1
  fi
  args+=("$REMOTE_HOST" "$REMOTE_PORT")
fi

exec "$BIN" "${args[@]}"
