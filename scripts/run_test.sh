#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
IP="${1:-127.0.0.1}"
PORT="${2:-2000}"

cd "$ROOT_DIR"

if [ ! -x bin/testcase ]; then
	echo "缺少 bin/testcase，请先执行：make clean && make"
	exit 1
fi

bin/testcase "$IP" "$PORT" all-basic
bin/testcase "$IP" "$PORT" hash-basic
bin/testcase "$IP" "$PORT" rbtree-basic
bin/testcase "$IP" "$PORT" skiplist-basic

KEY_SUFFIX="$$"

bin/testcase "$IP" "$PORT" raw "SET default_${KEY_SUFFIX} default_value" $'OK\r\n'
bin/testcase "$IP" "$PORT" raw "GET default_${KEY_SUFFIX}" $'default_value\r\n'

bin/testcase "$IP" "$PORT" raw "ASET array_${KEY_SUFFIX} array_value" $'OK\r\n'
bin/testcase "$IP" "$PORT" raw "AGET array_${KEY_SUFFIX}" $'array_value\r\n'

bin/testcase "$IP" "$PORT" raw "HSET hash_${KEY_SUFFIX} hash_value" $'OK\r\n'
bin/testcase "$IP" "$PORT" raw "HGET hash_${KEY_SUFFIX}" $'hash_value\r\n'

bin/testcase "$IP" "$PORT" raw "RSET rbtree_${KEY_SUFFIX} rbtree_value" $'OK\r\n'
bin/testcase "$IP" "$PORT" raw "RGET rbtree_${KEY_SUFFIX}" $'rbtree_value\r\n'

bin/testcase "$IP" "$PORT" raw "SSET skiplist_${KEY_SUFFIX} skiplist_value" $'OK\r\n'
bin/testcase "$IP" "$PORT" raw "SGET skiplist_${KEY_SUFFIX}" $'skiplist_value\r\n'

echo "命令冒烟测试通过"
