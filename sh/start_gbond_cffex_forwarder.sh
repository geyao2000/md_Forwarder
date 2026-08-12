#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"
RUN_SCRIPT="${SCRIPT_DIR}/run_gbond_cffex_forwarder.sh"
CONFIG_FILE="${FORWARDER_CONFIG:-${ROOT_DIR}/conf/forwarder.env}"
LOG_DIR="${ROOT_DIR}/log"
LOG_FILE="${LOG_DIR}/forwarder.out"
PROC_NAME='md_forwarder'
LEGACY_PROC='udp_forwarder'

if [[ -f "${CONFIG_FILE}" ]]; then
  # shellcheck disable=SC1090
  source "${CONFIG_FILE}"
fi

export MD_FORWARDER_CPU="${MD_FORWARDER_CPU:-1}"

if [[ ! -x "${RUN_SCRIPT}" ]]; then
  echo "[start] missing run script: ${RUN_SCRIPT}" >&2
  exit 1
fi

if [[ ! -x "${ROOT_DIR}/build/md_forwarder" ]]; then
  echo "[start] build first: cd ${ROOT_DIR} && cmake -S . -B build && cmake --build build -j" >&2
  exit 1
fi

EXISTING="$(pgrep -x "${PROC_NAME}" || true)"
if [[ -n "${EXISTING}" ]]; then
  echo "[start] md_forwarder already running: ${EXISTING}"
  pgrep -ax "${PROC_NAME}" || true
  exit 0
fi

LEGACY="$(pgrep -x "${LEGACY_PROC}" || true)"
if [[ -n "${LEGACY}" ]]; then
  echo "[start] legacy udp_forwarder still running: ${LEGACY}" >&2
  echo "[start] stop it first: ${SCRIPT_DIR}/stop_gbond_cffex_forwarder.sh" >&2
  exit 1
fi

mkdir -p "${LOG_DIR}"

echo "[start] launching md_forwarder (ExaNIC ingress, CPU=${MD_FORWARDER_CPU})"
nohup "${RUN_SCRIPT}" > "${LOG_FILE}" 2>&1 &

sleep 0.3
NEWPID="$(pgrep -x "${PROC_NAME}" || true)"
if [[ -z "${NEWPID}" ]]; then
  echo "[start] failed to start md_forwarder" >&2
  echo "[start] check log: ${LOG_FILE}" >&2
  exit 1
fi

echo "[start] md_forwarder started: ${NEWPID}"
echo "[start] log file: ${LOG_FILE}"
if command -v taskset >/dev/null 2>&1; then
  taskset -cp "${NEWPID}" 2>/dev/null || true
fi
