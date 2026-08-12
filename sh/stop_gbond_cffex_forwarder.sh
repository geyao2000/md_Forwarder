#!/usr/bin/env bash
set -euo pipefail

PROC_NAME='md_forwarder'
LEGACY_PROC='udp_forwarder'

stop_by_name() {
  local label="$1"
  local name="$2"
  local pids
  pids="$(pgrep -x "${name}" || true)"
  if [[ -z "${pids}" ]]; then
    return 0
  fi

  pgrep -ax "${name}" || true
  echo "[stop] sending TERM to ${label}: ${pids}"
  # shellcheck disable=SC2086
  kill ${pids} || true

  for _ in {1..20}; do
    sleep 0.2
    local remain
    remain="$(pgrep -x "${name}" || true)"
    if [[ -z "${remain}" ]]; then
      echo "[stop] ${label} stopped"
      return 0
    fi
  done

  remain="$(pgrep -x "${name}" || true)"
  if [[ -n "${remain}" ]]; then
    echo "[stop] still running, sending KILL to ${label}: ${remain}"
    # shellcheck disable=SC2086
    kill -9 ${remain} || true
  fi

  remain="$(pgrep -x "${name}" || true)"
  if [[ -n "${remain}" ]]; then
    echo "[stop] failed to stop ${label}: ${remain}" >&2
    return 1
  fi
  echo "[stop] ${label} stopped"
  return 0
}

if [[ -z "$(pgrep -x "${PROC_NAME}" || true)" && -z "$(pgrep -x "${LEGACY_PROC}" || true)" ]]; then
  echo "[stop] md_forwarder is not running"
  exit 0
fi

stop_by_name "md_forwarder" "${PROC_NAME}" || exit 1
stop_by_name "legacy udp_forwarder" "${LEGACY_PROC}" || exit 1
