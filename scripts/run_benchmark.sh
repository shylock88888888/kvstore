#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
IP="${1:-127.0.0.1}"
PORT="${2:-2000}"
COUNT="${3:-10000}"

cd "$ROOT_DIR"

if [ ! -x bin/benchmark_client ]; then
	echo "缺少 bin/benchmark_client，请先执行：make clean && make"
	exit 1
fi

extract_field() {
	local line="$1"
	local key="$2"
	printf '%s\n' "$line" | tr ' ' '\n' | awk -F= -v k="$key" '$1 == k {print $2}'
}

print_file_sizes() {
	printf '\n文件大小：\n'
	printf '| 文件 | 大小(bytes) |\n'
	printf '|---|---:|\n'
	for file in bin/kvstore bin/testcase bin/benchmark_client data/wal.log data/snapshot.db data/runtime.log; do
		if [ -e "$file" ]; then
			printf '| %s | %s |\n' "$file" "$(stat -c '%s' "$file")"
		else
			printf '| %s | - |\n' "$file"
		fi
	done
}

echo "开始运行 SET benchmark..."
SET_OUTPUT="$(bin/benchmark_client "$IP" "$PORT" set "$COUNT")"
printf '%s\n' "$SET_OUTPUT"

echo "开始运行 GET benchmark..."
GET_OUTPUT="$(bin/benchmark_client "$IP" "$PORT" get "$COUNT")"
printf '%s\n' "$GET_OUTPUT"

printf '\nBenchmark 汇总：\n'
printf '| mode | total | success | failed | elapsed_ms | qps | avg_latency_ms |\n'
printf '|---|---:|---:|---:|---:|---:|---:|\n'
for line in "$SET_OUTPUT" "$GET_OUTPUT"; do
	printf '| %s | %s | %s | %s | %s | %s | %s |\n' \
		"$(extract_field "$line" mode)" \
		"$(extract_field "$line" total)" \
		"$(extract_field "$line" success)" \
		"$(extract_field "$line" failed)" \
		"$(extract_field "$line" elapsed_ms)" \
		"$(extract_field "$line" qps)" \
		"$(extract_field "$line" avg_latency_ms)"
done

print_file_sizes
