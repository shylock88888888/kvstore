#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
PORT="${1:-2000}"
ENGINE="${2:-hash}"
SERVER_PID=""

cleanup() {
	if [ -n "$SERVER_PID" ] && kill -0 "$SERVER_PID" 2>/dev/null; then
		kill -INT "$SERVER_PID" 2>/dev/null || true
		wait "$SERVER_PID" 2>/dev/null || true
	fi
}

start_server() {
	(
		cd "$ROOT_DIR/data"
		../bin/kvstore "$PORT" master "$ENGINE" > runtime.log 2>&1
	) &
	SERVER_PID="$!"
	sleep 1
}

stop_server_with_snapshot() {
	kill -INT "$SERVER_PID" 2>/dev/null || true
	wait "$SERVER_PID" 2>/dev/null || true
	SERVER_PID=""
}

trap cleanup EXIT

cd "$ROOT_DIR"

if [ ! -x bin/kvstore ] || [ ! -x bin/testcase ]; then
	echo "缺少 bin/kvstore 或 bin/testcase，请先执行：make clean && make"
	exit 1
fi

scripts/clean_data.sh
start_server

bin/testcase 127.0.0.1 "$PORT" raw "SET snap_default default_value" $'OK\r\n'
bin/testcase 127.0.0.1 "$PORT" raw "ASET snap_array array_value" $'OK\r\n'
bin/testcase 127.0.0.1 "$PORT" raw "HSET snap_hash hash_value" $'OK\r\n'
bin/testcase 127.0.0.1 "$PORT" raw "RSET snap_rbtree rbtree_value" $'OK\r\n'
bin/testcase 127.0.0.1 "$PORT" raw "SSET snap_skiplist skiplist_value" $'OK\r\n'

stop_server_with_snapshot

if [ ! -s data/snapshot.db ]; then
	echo "snapshot.db 没有生成"
	exit 1
fi

grep -q "ASET snap_array" data/snapshot.db
grep -q "HSET snap_hash" data/snapshot.db
grep -q "RSET snap_rbtree" data/snapshot.db
grep -q "SSET snap_skiplist" data/snapshot.db

start_server

bin/testcase 127.0.0.1 "$PORT" raw "GET snap_default" $'default_value\r\n'
bin/testcase 127.0.0.1 "$PORT" raw "AGET snap_array" $'array_value\r\n'
bin/testcase 127.0.0.1 "$PORT" raw "HGET snap_hash" $'hash_value\r\n'
bin/testcase 127.0.0.1 "$PORT" raw "RGET snap_rbtree" $'rbtree_value\r\n'
bin/testcase 127.0.0.1 "$PORT" raw "SGET snap_skiplist" $'skiplist_value\r\n'

echo "Snapshot save/load 冒烟测试通过"
