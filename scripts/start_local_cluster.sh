#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BINARY="$ROOT_DIR/build/cache_node"
LOG_DIR="$ROOT_DIR/logs"
PID_DIR="$ROOT_DIR/.pids"
PORTS=(7001 7002 7003)

if [[ ! -x "$BINARY" ]]; then
  echo "cache_node binary not found. Build first with: cmake -S . -B build && cmake --build build" >&2
  exit 1
fi

mkdir -p "$LOG_DIR" "$PID_DIR"
for port in "${PORTS[@]}"; do
  pid_file="$PID_DIR/cache-node-$port.pid"
  if [[ -f "$pid_file" ]] && kill -0 "$(cat "$pid_file")" 2>/dev/null; then
    echo "Node on port $port already appears to be running (PID $(cat "$pid_file"))."
    continue
  fi
  nohup "$BINARY" --port "$port" --capacity 10000 >"$LOG_DIR/cache-node-$port.log" 2>&1 &
  pid=$!
  echo "$pid" > "$pid_file"
  sleep 0.2
  if ! kill -0 "$pid" 2>/dev/null; then
    echo "Node on port $port failed to start. Check $LOG_DIR/cache-node-$port.log" >&2
    exit 1
  fi
  echo "Started cache node on port $port (PID $pid)."
done

echo "Cluster endpoints: 127.0.0.1:7001, 127.0.0.1:7002, 127.0.0.1:7003"
