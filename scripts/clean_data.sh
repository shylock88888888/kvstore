#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"

rm -f "$ROOT_DIR/data/wal.log"
rm -f "$ROOT_DIR/data/snapshot.db"
rm -f "$ROOT_DIR/data/snapshot.db.tmp"
rm -f "$ROOT_DIR/data/runtime.log"

echo "已清理 data/wal.log data/snapshot.db data/snapshot.db.tmp data/runtime.log"
