#!/bin/bash
# Cron 盘前启动 md_forwarder（工作日 08:45，早于 cffex_x10 08:50）
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
LOG_FILE="/tmp/md_forwarder_daily_start.log"

{
  echo "[$(date '+%F %T')] START md_forwarder daily"
  "${SCRIPT_DIR}/start_gbond_cffex_forwarder.sh"
  if pgrep -ax md_forwarder >/dev/null 2>&1; then
    pgrep -ax md_forwarder
    ls -l /dev/shm/mdfwd_ring0 2>/dev/null || true
  else
    echo "[$(date '+%F %T')] ERROR: md_forwarder not running after start"
    exit 1
  fi
  echo "[$(date '+%F %T')] DONE"
} >> "${LOG_FILE}" 2>&1
