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

cat > data/wal.log <<'WAL'
HSET wal_good_1 value_1
BROKEN WAL RECORD
HSET wal_good_2 value_2
WAL

(
	cd "$ROOT_DIR/data"
	../bin/kvstore "$PORT" master "$ENGINE" > runtime.log 2>&1
) &
SERVER_PID="$!"
sleep 1

bin/testcase 127.0.0.1 "$PORT" raw "HGET wal_good_1" $'value_1\r\n'
bin/testcase 127.0.0.1 "$PORT" raw "HGET wal_good_2" $'value_2\r\n'

grep -q "WAL 回放跳过坏记录" data/runtime.log
grep -q "WAL 回放完成，存在已跳过的坏记录" data/runtime.log

echo "WAL 坏记录回放冒烟测试通过"
