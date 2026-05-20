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

trap cleanup EXIT

cd "$ROOT_DIR"

if [ ! -x bin/kvstore ] || [ ! -x bin/testcase ]; then
	echo "缺少 bin/kvstore 或 bin/testcase，请先执行：make clean && make"
	exit 1
fi

scripts/clean_data.sh

(
	cd "$ROOT_DIR/data"
	../bin/kvstore "$PORT" master "$ENGINE" > runtime.log 2>&1
) &
SERVER_PID="$!"

sleep 1

bin/testcase 127.0.0.1 "$PORT" raw "SET wal_replay_key wal_replay_value" $'OK\r\n'

if [ ! -f data/wal.log ]; then
	echo "WAL 文件没有生成"
	exit 1
fi

BEFORE_LINES="$(wc -l < data/wal.log)"
echo "WAL 回放前 wal.log 行数：$BEFORE_LINES"

# 这里使用 SIGKILL，专门测试 WAL replay。
# SIGINT/SIGTERM 会触发服务端 snapshot_save() 并重置 WAL。
kill -KILL "$SERVER_PID" 2>/dev/null || true
wait "$SERVER_PID" 2>/dev/null || true
SERVER_PID=""

(
	cd "$ROOT_DIR/data"
	../bin/kvstore "$PORT" master "$ENGINE" > runtime.log 2>&1
) &
SERVER_PID="$!"

sleep 1

bin/testcase 127.0.0.1 "$PORT" raw "GET wal_replay_key" $'wal_replay_value\r\n'

AFTER_LINES="$(wc -l < data/wal.log)"
echo "WAL 回放后 wal.log 行数：$AFTER_LINES"

if [ "$AFTER_LINES" != "$BEFORE_LINES" ]; then
	echo "WAL 回放过程中行数发生变化"
	exit 1
fi

echo "WAL replay 冒烟测试通过"
