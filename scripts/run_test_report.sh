#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
PORT="${1:-2000}"
ENGINE="${2:-hash}"
BENCH_COUNT="${3:-10000}"
REPORT_FILE=""
SERVER_PID=""
SUMMARY_ROWS=""

cleanup() {
	if [ -n "$SERVER_PID" ] && kill -0 "$SERVER_PID" 2>/dev/null; then
		kill -INT "$SERVER_PID" 2>/dev/null || true
		wait "$SERVER_PID" 2>/dev/null || true
	fi
}

now_ms() {
	date +%s%3N
}

elapsed_ms() {
	local begin="$1"
	local end="$2"
	echo $((end - begin))
}

extract_field() {
	local line="$1"
	local key="$2"
	printf '%s\n' "$line" | tr ' ' '\n' | awk -F= -v k="$key" '$1 == k {print $2}'
}

append_summary() {
	local name="$1"
	local status="$2"
	local elapsed="$3"
	local qps="$4"
	local note="$5"
	SUMMARY_ROWS="${SUMMARY_ROWS}| ${name} | ${status} | ${elapsed} | ${qps} | ${note} |
"
}

run_step() {
	local name="$1"
	shift
	local begin
	local end
	begin="$(now_ms)"
	if "$@"; then
		end="$(now_ms)"
		append_summary "$name" "PASS" "$(elapsed_ms "$begin" "$end")" "-" "-"
	else
		end="$(now_ms)"
		append_summary "$name" "FAIL" "$(elapsed_ms "$begin" "$end")" "-" "命令失败：$*"
	fi
	return 0
}

start_server() {
	(
		cd "$ROOT_DIR/data"
		../bin/kvstore "$PORT" master "$ENGINE" > runtime.log 2>&1
	) &
	SERVER_PID="$!"
	sleep 1
}

stop_server() {
	if [ -n "$SERVER_PID" ] && kill -0 "$SERVER_PID" 2>/dev/null; then
		kill -INT "$SERVER_PID" 2>/dev/null || true
		wait "$SERVER_PID" 2>/dev/null || true
	fi
	SERVER_PID=""
}

run_command_smoke() {
	local ret=0
	scripts/clean_data.sh >/dev/null
	start_server
	scripts/run_test.sh 127.0.0.1 "$PORT" >/tmp/kvstore-run-test-$$.log 2>&1 || ret=$?
	stop_server
	return "$ret"
}

run_benchmark_pair() {
	local begin
	local end
	local set_output
	local get_output
	local set_qps
	local get_qps
	local set_elapsed
	local get_elapsed
	local ret=0

	scripts/clean_data.sh >/dev/null
	start_server

	begin="$(now_ms)"
	set_output="$(bin/benchmark_client 127.0.0.1 "$PORT" set "$BENCH_COUNT")" || ret=$?
	if [ "$ret" -eq 0 ]; then
		get_output="$(bin/benchmark_client 127.0.0.1 "$PORT" get "$BENCH_COUNT")" || ret=$?
	fi
	end="$(now_ms)"

	stop_server

	if [ "$ret" -ne 0 ]; then
		append_summary "benchmark-set/get" "FAIL" "$(elapsed_ms "$begin" "$end")" "-" "benchmark_client 执行失败"
		printf '%s\n%s\n' "$set_output" "$get_output" > /tmp/kvstore-benchmark-$$.log
		return 0
	fi

	set_qps="$(extract_field "$set_output" qps)"
	get_qps="$(extract_field "$get_output" qps)"
	set_elapsed="$(extract_field "$set_output" elapsed_ms)"
	get_elapsed="$(extract_field "$get_output" elapsed_ms)"

	append_summary "benchmark-set" "PASS" "$set_elapsed" "$set_qps" "count=$BENCH_COUNT"
	append_summary "benchmark-get" "PASS" "$get_elapsed" "$get_qps" "count=$BENCH_COUNT"

	printf '%s\n%s\n' "$set_output" "$get_output" > /tmp/kvstore-benchmark-$$.log
	echo "$(elapsed_ms "$begin" "$end")" >/tmp/kvstore-benchmark-total-$$.log
}

write_report() {
	local report="$1"
	{
		printf '# KVStore 测试报告\n\n'
		printf '- 时间：%s\n' "$(date '+%Y-%m-%d %H:%M:%S')"
		printf '- 端口：%s\n' "$PORT"
		printf '- 默认 engine：%s\n' "$ENGINE"
		printf '- benchmark 请求数：%s\n\n' "$BENCH_COUNT"

		printf '## 测试汇总\n\n'
		printf '| 测试项 | 结果 | 耗时(ms) | QPS | 说明 |\n'
		printf '|---|---|---:|---:|---|\n'
		printf '%s' "$SUMMARY_ROWS"

		printf '\n## 文件大小\n\n'
		printf '| 文件 | 大小(bytes) |\n'
		printf '|---|---:|\n'
		for file in bin/kvstore bin/testcase bin/benchmark_client data/wal.log data/snapshot.db data/runtime.log; do
			if [ -e "$ROOT_DIR/$file" ]; then
				printf '| %s | %s |\n' "$file" "$(stat -c '%s' "$ROOT_DIR/$file")"
			else
				printf '| %s | - |\n' "$file"
			fi
		done

		if [ -f /tmp/kvstore-benchmark-$$.log ]; then
			printf '\n## Benchmark 原始输出\n\n```text\n'
			cat /tmp/kvstore-benchmark-$$.log
			printf '```\n'
		fi
	} > "$report"
}

trap cleanup EXIT

cd "$ROOT_DIR"

if [ ! -x bin/kvstore ] || [ ! -x bin/testcase ] || [ ! -x bin/benchmark_client ]; then
	echo "缺少 bin/kvstore、bin/testcase 或 bin/benchmark_client，请先执行：make clean && make"
	exit 1
fi

REPORT_FILE="$ROOT_DIR/data/test_report_$(date '+%Y%m%d_%H%M%S').md"

run_step "command-smoke" run_command_smoke
run_benchmark_pair
run_step "wal-replay" scripts/test_wal_replay.sh "$PORT" "$ENGINE"
run_step "wal-corrupt" scripts/test_wal_corrupt.sh "$PORT" "$ENGINE"
run_step "snapshot" scripts/test_snapshot.sh "$PORT" "$ENGINE"
run_step "replication" scripts/test_replication.sh "$PORT" "$ENGINE"

write_report "$REPORT_FILE"

printf '\n测试报告已生成：%s\n\n' "$REPORT_FILE"
cat "$REPORT_FILE"
