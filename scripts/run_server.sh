#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
PORT="${1:-2000}"
ROLE="${2:-master}"
ENGINE="${3:-hash}"
MASTER_IP="${4:-127.0.0.1}"

cd "$ROOT_DIR/data"

if [ "$ROLE" = "slave" ]; then
	exec ../bin/kvstore "$MASTER_IP" "$PORT" slave "$ENGINE"
fi

exec ../bin/kvstore "$PORT" master "$ENGINE"
