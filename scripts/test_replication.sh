#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
PORT="${1:-2000}"
ENGINE="${2:-hash}"
MASTER_PID=""
SLAVE_PID=""
SLAVE_DATA_DIR="${TMPDIR:-/tmp}/kvstore-slave-data-$$"

cleanup() {
	if [ -n "$SLAVE_PID" ] && kill -0 "$SLAVE_PID" 2>/dev/null; then
		kill -INT "$SLAVE_PID" 2>/dev/null || true
		wait "$SLAVE_PID" 2>/dev/null || true
	fi
	if [ -n "$MASTER_PID" ] && kill -0 "$MASTER_PID" 2>/dev/null; then
		kill -INT "$MASTER_PID" 2>/dev/null || true
		wait "$MASTER_PID" 2>/dev/null || true
	fi
	rm -rf "$SLAVE_DATA_DIR"
}

trap cleanup EXIT

cd "$ROOT_DIR"

if [ ! -x bin/kvstore ] || [ ! -x bin/testcase ]; then
	echo "缺少 bin/kvstore 或 bin/testcase，请先执行：make clean && make"
	exit 1
fi

scripts/clean_data.sh
mkdir -p "$SLAVE_DATA_DIR"

(
	cd "$ROOT_DIR/data"
	../bin/kvstore "$PORT" master "$ENGINE" > runtime.log 2>&1
) &
MASTER_PID="$!"
sleep 1

bin/testcase 127.0.0.1 "$PORT" raw "ASET repl_array array_value" $'OK\r\n'
bin/testcase 127.0.0.1 "$PORT" raw "HSET repl_hash hash_value" $'OK\r\n'
bin/testcase 127.0.0.1 "$PORT" raw "RSET repl_rbtree rbtree_value" $'OK\r\n'
bin/testcase 127.0.0.1 "$PORT" raw "SSET repl_skiplist skiplist_value" $'OK\r\n'

(
	cd "$SLAVE_DATA_DIR"
	"$ROOT_DIR/bin/kvstore" 127.0.0.1 "$PORT" slave "$ENGINE" > runtime.log 2>&1
) &
SLAVE_PID="$!"
sleep 2

bin/testcase 127.0.0.1 "$PORT" raw "HSET repl_after_start after_value" $'OK\r\n'
sleep 1

kill -INT "$SLAVE_PID" 2>/dev/null || true
wait "$SLAVE_PID" 2>/dev/null || true
SLAVE_PID=""

if [ ! -s "$SLAVE_DATA_DIR/snapshot.db" ]; then
	echo "slave 没有生成 snapshot.db"
	echo "slave 日志："
	cat "$SLAVE_DATA_DIR/runtime.log" 2>/dev/null || true
	exit 1
fi

grep -q "ASET repl_array" "$SLAVE_DATA_DIR/snapshot.db"
grep -q "HSET repl_hash" "$SLAVE_DATA_DIR/snapshot.db"
grep -q "RSET repl_rbtree" "$SLAVE_DATA_DIR/snapshot.db"
grep -q "SSET repl_skiplist" "$SLAVE_DATA_DIR/snapshot.db"
grep -q "HSET repl_after_start" "$SLAVE_DATA_DIR/snapshot.db"

echo "复制 full-sync 和增量写入冒烟测试通过"
