# KVStore v1.0 Core

KVStore 是一个轻量级 C/C++ Key-Value 存储服务器项目。项目使用 TCP 文本协议、Linux 网络 I/O 后端、内存存储引擎、简化 WAL/Snapshot 持久化，以及单 Master-Slave 异步复制。

v1.0 Core 版本重点是把核心架构整理清楚，方便测试、展示和继续重构。它不是 Redis，没有实现 Raft，也不提供强一致保证。

## 技术栈

- 语言：C/C++
- 平台：Linux / WSL2
- 网络 I/O 后端：
  - Reactor：基于 epoll，是当前默认推荐后端
  - Proactor：基于 io_uring，作为扩展后端保留
  - NtyCo：协程后端，作为扩展后端保留
- 存储引擎：
  - array
  - hash
  - rbtree
  - skiplist
- 持久化：
  - 简化 WAL append/replay
  - 简化 Snapshot save/load
- 复制：
  - 单 Master-Slave 异步复制

## 架构

```text
client / testcase / benchmark_client
        |
        v
Network Backend
  Reactor / Proactor / NtyCo
        |
        v
Protocol
  把请求文本解析成 command_t
        |
        v
Dispatcher
  执行 command_t 并生成响应
        |
        v
Engine
  kvs_engine_t 统一包装
        |
        v
Concrete Engines
  array / hash / rbtree / skiplist
```

持久化和复制挂在命令执行路径上：

- WAL 记录成功写命令，并通过 protocol + dispatcher 回放。
- Snapshot save/load 使用 engine 的 `dump/load` 接口。
- Snapshot 会在服务退出时保存，也会在客户端成功写入后按时间间隔触发。
- Replication 把 Master 上成功执行的写命令异步转发给 Slave。

## 目录结构

```text
kvstore-finish/
|-- include/
|   |-- dispatcher.h
|   |-- engine.h
|   |-- error.h
|   |-- kvstore.h
|   |-- protocol.h
|   |-- server.h
|   `-- session.h
|-- src/
|   |-- dispatcher.c
|   |-- engine.c
|   |-- kvstore.c
|   |-- protocol.c
|   |-- reactor.c
|   |-- proactor.c
|   |-- ntyco.c
|   |-- wal.c
|   |-- snapshot.c
|   `-- ...
|-- test/
|   |-- testcase.c
|   |-- benchmark_client.c
|   `-- test_*.txt
|-- docs/
|-- scripts/
|-- data/
|-- bin/
|-- Makefile
`-- README.md
```

## include 头文件职责

- `include/kvstore.h`：项目公共入口 / 核心声明，汇总全局配置、节点角色、网络后端入口、存储结构接口、WAL/Snapshot/内存分配接口等公共声明。
- `include/protocol.h`：协议解析层，定义 `command_type_t`、`command_t`，声明命令识别、普通命令解析、length-style 命令解析、写命令判断和 value 转义接口。
- `include/dispatcher.h`：命令分发层，定义请求来源 `request_source_t`，声明把 `command_t` 分发到默认 engine 或指定 engine 的执行接口。
- `include/engine.h`：存储引擎抽象层，定义统一的 `kvs_engine_t` 接口，声明 engine 查找、全量 dump/load 接口。
- `include/server.h`：Reactor 网络连接层，定义 Reactor 后端连接状态 `struct conn`、连接类型和请求/响应回调入口。
- `include/session.h`：跨网络后端的会话处理层，定义 `kvs_session_t`，统一处理半包、length-style 命令、响应拼接、复制触发和请求来源。
- `include/error.h`：响应与日志工具层，定义内部状态码，声明协议响应生成、响应判断和日志输出接口。

## 编译

请在 Linux 或 WSL2 环境编译：

```bash
make clean
make
```

指定网络后端：

```bash
make BACKEND=reactor
make BACKEND=proactor
make BACKEND=ntyco
```

默认输出：

```text
bin/kvstore
bin/testcase
bin/benchmark_client
```

说明：

- 当前不支持 Windows / MinGW 原生编译。
- `BACKEND=proactor` 需要 liburing。
- `BACKEND=ntyco` 需要保留的 NtyCo 依赖能正常构建。

## 运行

建议从 `data/` 启动服务，这样 WAL、Snapshot 等运行时文件会留在 `data/`：

```bash
cd data
../bin/kvstore 2000 master hash
```

默认 engine 启动示例：

```bash
../bin/kvstore 2000 master array
../bin/kvstore 2000 master hash
../bin/kvstore 2000 master rbtree
../bin/kvstore 2000 master skiplist
```

如果不传 engine，默认使用 `array`：

```bash
../bin/kvstore 2000 master
```

Slave 模式：

```bash
../bin/kvstore <master_ip> <master_port> slave
../bin/kvstore <master_ip> <master_port> slave hash
```

## 命令

普通命令走启动时选择的默认 engine：

```text
SET key value
GET key
DEL key
MOD key value
EXIST key
```

带前缀的兼容命令会强制访问指定 engine：

```text
ASET / AGET / ADEL / AMOD / AEXIST  -> array
HSET / HGET / HDEL / HMOD / HEXIST  -> hash
RSET / RGET / RDEL / RMOD / REXIST  -> rbtree
SSET / SGET / SDEL / SMOD / SEXIST  -> skiplist
```

这些前缀命令用于兼容、调试、Snapshot 记录和 full sync 记录。测试默认 engine 时应使用普通命令，不要使用 A/H/R/S 前缀命令。

## 持久化边界

- WAL 只记录客户端路径中执行成功的写命令。
- WAL replay 使用 `REQUEST_FROM_WAL`，不会再次写 WAL；遇到格式错误的记录会跳过并打印统计。
- Snapshot save/load 使用 `engine->dump/load`。
- Master full sync 在 `RESETALL` 后发送 engine dump 记录。
- 周期性 Snapshot 是请求驱动的：客户端成功写入后按时间间隔触发。

### Snapshot 写入逻辑

snapshot 写入的逻辑是：

1. 服务退出，比如 `Ctrl+C`
2. 如果距离上次 snapshot 满 60 秒，则调用：

```text
snapshot_save("snapshot.db")
```

并且是直接从现有的四个引擎里面去直接读取数据加入 snapshot，同时在最后把 `wal.log` 清空。

### 服务器启动时的逻辑

在服务器启动时，会直接：

1. 先加载 `snapshot.db`

加载时使用的是：

```text
main
  -> snapshot_load
    -> kvs_engine_load_all
      -> engine->load
        -> engine_load_from_snapshot
          -> xxx_engine_set
            -> kvs_xxx_set
```

2. 再回放 `wal.log`，防止异常退出时 `wal.log` 里面残留的数据。

回放的逻辑是：

```text
main
  -> wal_replay
    -> replay_cb
      -> kvs_protocol_wal
        -> kvs_protocol_apply
          -> protocol_parse_command
            -> kvs_dispatch_command_from
              -> dispatch_xxx
                -> engine->xxx
                  -> kvs_xxx_xxx
```

### 客户端写入 60 秒逻辑

在中间的客户端写入 60 秒的逻辑是：

```text
客户端成功写入
  -> kvs_session_process
    -> maybe_snapshot_after_write
      -> 判断距离上次记录时间是否 >= 60 秒
        -> snapshot_save
          -> kvs_engine_dump_all
            -> engine->dump
              -> wal_reset
```

### 服务器关闭时的逻辑

在服务器关闭时：

```text
当前内存完整数据 -> snapshot.db
wal.log -> 清空
```

函数链是：

```text
Ctrl+C
  -> signal_handler
    -> snapshot_save
      -> kvs_engine_dump_all
        -> engine->dump
          -> xxx_foreach
            -> engine_dump_cb
              -> rename snapshot
                -> wal_reset
                  -> dest_kvengine
                    -> exit
```

注：这里的小巧思是先把新的 Snapshot 写到临时文件 `.tmp` 里，确认写完整之后，再替换正式文件 `snapshot.db`。
```


## 复制边界

- 当前复制是单 Master-Slave 异步复制。
- Master 把成功写命令转发给 Slave。
- Slave 回放收到的命令。
- 没有 Raft、自动选主、故障切换或强一致保证。

## 测试

先启动服务：

```bash
cd data
rm -f wal.log snapshot.db runtime.log
../bin/kvstore 2000 master hash
```

在项目根目录运行 testcase：

```bash
bin/testcase 127.0.0.1 2000 all-basic
bin/testcase 127.0.0.1 2000 hash-basic
bin/testcase 127.0.0.1 2000 rbtree-basic
bin/testcase 127.0.0.1 2000 skiplist-basic
```

测试说明：

- [基础命令](test/test_commands.txt)
- [默认 engine](test/test_default_engine.txt)
- [旧前缀兼容命令](test/test_legacy_prefix.txt)
- [持久化](test/test_persistence.txt)
- [主从复制](test/test_replication.txt)

## Benchmark

编译：

```bash
make clean
make BACKEND=reactor
```

启动服务：

```bash
cd data
rm -f wal.log snapshot.db runtime.log
../bin/kvstore 2000 master hash
```

运行 benchmark client：

```bash
bin/benchmark_client 127.0.0.1 2000 set 10000
bin/benchmark_client 127.0.0.1 2000 get 10000
```

跑 `get` 前请先跑一次 `set`，保证测试 key 已存在。

Benchmark 结果不要当成通用性能结论。每次记录时要写清 backend、engine、虚拟机资源、命令数量、value 大小和 git commit。

## 脚本

```bash
scripts/clean_data.sh
scripts/run_server.sh
scripts/run_test.sh
scripts/run_test_report.sh
scripts/run_benchmark.sh
scripts/test_wal_replay.sh
scripts/test_wal_corrupt.sh
scripts/test_snapshot.sh
scripts/test_replication.sh
```

脚本请在项目根目录运行。

`scripts/run_test_report.sh` 会启动服务并依次运行命令测试、benchmark、WAL、Snapshot 和复制冒烟测试。结束后会在 `data/` 生成 Markdown 测试报告，内容包括测试项耗时、benchmark QPS、成功/失败状态和关键文件大小。

## 文档

- [架构](docs/architecture.md)
- [协议](docs/protocol.md)
- [Engine](docs/engine.md)
- [持久化](docs/persistence.md)
- [复制](docs/replication.md)
- [Benchmark](docs/benchmark.md)

## 后续计划

- 为 WAL 增加 checksum / version，并补充部分写入恢复测试。
- 保存 benchmark 结果文件，记录 backend、engine、虚拟机资源和 git commit。
- 持续对比验证 Proactor / NtyCo 与 Reactor 的行为一致性。
- 改进复制可靠性，例如 offset/ack 或更清晰的重连策略。
