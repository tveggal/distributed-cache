#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PID_DIR="$ROOT_DIR/.pids"

for port in 7001 7002 7003; do
  pid_file="$PID_DIR/cache-node-$port.pid"
  if [[ ! -f "$pid_file" ]]; then
    continue
  fi
  pid="$(cat "$pid_file")"
  if kill -0 "$pid" 2>/dev/null; then
    kill -TERM "$pid"
    echo "Stopped cache node on port $port (PID $pid)."
  else
    echo "Cache node on port $port is not running."
  fi
  rm -f "$pid_file"
done
