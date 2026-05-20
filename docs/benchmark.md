# Benchmark

项目提供 `test/benchmark_client.c`，用于简单的单线程压测。

benchmark client 故意保持简单：

- 只使用 TCP；
- 不依赖第三方库；
- 不使用多线程；
- 支持 `set` 和 `get`；
- 输出请求总数、成功数、失败数、总耗时、QPS 和平均延迟。

不要把 benchmark 输出当成通用性能结论。每次记录结果时都要写清测试环境和命令。

## 编译

```bash
make clean
make BACKEND=reactor
```

输出：

```text
bin/benchmark_client
```

## 启动服务

```bash
cd data
rm -f wal.log snapshot.db runtime.log
../bin/kvstore 2000 master hash
```

## 运行 Benchmark

在项目根目录执行：

```bash
bin/benchmark_client 127.0.0.1 2000 set 10000
bin/benchmark_client 127.0.0.1 2000 get 10000
```

跑 `get` 前请先跑 `set`，保证 benchmark key 已存在。

也可以使用脚本自动输出表格：

```bash
scripts/run_benchmark.sh 127.0.0.1 2000 10000
```

脚本会汇总 `set/get` 的耗时、QPS、平均延迟，并列出关键文件大小。

## 输出字段

客户端会打印：

```text
mode
total
success
failed
elapsed_ms
qps
avg_latency_ms
```

## 完整测试报告

如果希望一次性跑命令测试、benchmark、WAL、Snapshot 和复制测试：

```bash
scripts/run_test_report.sh 2000 hash 10000
```

报告会保存到：

```text
data/test_report_YYYYMMDD_HHMMSS.md
```

报告内容包括：

- 每个测试项是否通过；
- 每个测试项耗时；
- benchmark 的 QPS 和平均延迟；
- `bin/` 与 `data/` 下关键文件大小；
- benchmark 原始输出。

## 结果记录模板

```text
date:
git_commit:
backend:
server_command:
benchmark_command:
default_engine:
mode:
total_requests:
success:
failed:
elapsed_ms:
qps:
avg_latency_ms:
vm_cpu:
vm_memory:
wal_snapshot_state:
notes:
```

## testcase 中的计时模式

`test/testcase.c` 里也有一些类似 benchmark 的模式：

```bash
bin/testcase 127.0.0.1 2000 rbtree-write-10k
bin/testcase 127.0.0.1 2000 rbtree-bench-100k
```

这些模式适合粗略本地验证，但没有覆盖全部 engine，也不是标准压测结果。

## 限制

- 单 client connection；
- 没有并发模型；
- 结果受 VM、backend、编译参数、WAL/Snapshot 状态和宿主机负载影响；
- 默认不测试 replication。
