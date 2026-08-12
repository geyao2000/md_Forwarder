#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"
RUN_SCRIPT="${SCRIPT_DIR}/run_gbond_cffex_shm_dumper.sh"
LOG_DIR="${ROOT_DIR}/log"
LOG_FILE="${LOG_DIR}/dumper.out"
PID_FILE="${LOG_DIR}/dumper.pid"
PROC_NAME='shm_dumper'

if [[ ! -x "${RUN_SCRIPT}" ]]; then
  echo "[start] missing run script: ${RUN_SCRIPT}" >&2
  exit 1
fi

if [[ ! -x "${ROOT_DIR}/build/shm_dumper" ]]; then
  echo "[start] build first: cd ${ROOT_DIR} && cmake -S . -B build && cmake --build build -j" >&2
  exit 1
fi

if ! pgrep -x md_forwarder >/dev/null 2>&1; then
  echo "[start] warning: md_forwarder is not running (dumper needs shm publisher)" >&2
fi

EXISTING="$(pgrep -x "${PROC_NAME}" || true)"
if [[ -n "${EXISTING}" ]]; then
  echo "[start] shm_dumper already running: ${EXISTING}"
  pgrep -ax "${PROC_NAME}" || true
  exit 0
fi

mkdir -p "${LOG_DIR}" "${ROOT_DIR}/dump"

echo "[start] launching shm_dumper (low priority, MD_DUMPER_CPU=${MD_DUMPER_CPU:-4})"
nohup "${RUN_SCRIPT}" > "${LOG_FILE}" 2>&1 < /dev/null &
echo $! > "${PID_FILE}"

sleep 0.3
NEWPID="$(pgrep -x "${PROC_NAME}" || true)"
if [[ -z "${NEWPID}" ]]; then
  echo "[start] failed to start shm_dumper" >&2
  echo "[start] check log: ${LOG_FILE}" >&2
  rm -f "${PID_FILE}"
  exit 1
fi

echo "[start] shm_dumper started: ${NEWPID}"
echo "[start] log file: ${LOG_FILE}"
echo "[start] pid file: ${PID_FILE}"
if command -v taskset >/dev/null 2>&1; then
  taskset -cp "${NEWPID}" 2>/dev/null || true
fi
