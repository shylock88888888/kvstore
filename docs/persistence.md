# 持久化

KVStore v1.0 Core 包含简化 WAL 和 Snapshot 持久化。

这不是生产级持久化系统，主要用于项目恢复流程验证。

## 文件

```text
src/wal.c
src/snapshot.c
```

相关声明目前在：

```text
include/kvstore.h
```

## WAL Append

WAL append 记录普通客户端请求路径中执行成功的写命令。

典型运行时文件：

```text
data/wal.log
```

## WAL Replay

回放路径：

```text
wal_replay()
        |
        v
replay callback
        |
        v
protocol_parse_command()
        |
        v
kvs_dispatch_command_from(..., REQUEST_FROM_WAL)
```

WAL replay 不直接调用 `array/hash/rbtree/skiplist` 函数，而是走 protocol + dispatcher。

`REQUEST_FROM_WAL` 用来标记命令来源。回放时不会把同一条命令再次写入 WAL。

Replay 会打印简单统计：

```text
WAL replay summary: total=<n> applied=<n> skipped_empty=<n> failed=<n>
```

格式错误的记录会被跳过，后面的有效记录仍会继续回放。

## Snapshot Save

典型运行时文件：

```text
data/snapshot.db
```

Snapshot save 当前流程：

- 调用 `kvs_engine_dump_all()`；
- 每个 engine 通过自己的 `engine->dump` 写出记录；
- 记录带明确 engine 前缀，例如 `ASET`、`HSET`、`RSET`、`SSET`；
- 先写 `snapshot.db.tmp`，成功后 rename 成 `snapshot.db`；
- 保存成功后 reset WAL。

Snapshot 会在服务退出时保存，也会在客户端成功写命令后按时间间隔触发。

## Snapshot Load

Snapshot load 当前流程：

- 读取 snapshot 记录；
- 复用 protocol helper 处理 length-style 记录；
- 调用 `kvs_engine_load_all()`；
- 每个 engine 只恢复属于自己的命令前缀记录。

## 请求来源标记

当前来源标记：

```text
REQUEST_FROM_CLIENT
REQUEST_FROM_WAL
REQUEST_FROM_SNAPSHOT
REQUEST_FROM_REPLICATION
```

这些标记让 persistence 和 replication 复用执行逻辑时仍能区分命令来源。

## 当前限制

- Snapshot 仍是简单全量文件 save/load。
- 周期性 Snapshot 是请求驱动的，服务空闲时不会主动运行。
- WAL 和 Snapshot 格式是项目自定义格式，目前没有 checksum 或 version header。
- 修改后需要结合 testcase 和手工检查验证恢复行为。

## 测试方式

WAL replay 冒烟测试：

```bash
scripts/test_wal_replay.sh 2000 hash
```

WAL 坏记录回放测试：

```bash
scripts/test_wal_corrupt.sh 2000 hash
```

Snapshot 冒烟测试：

```bash
scripts/test_snapshot.sh 2000 hash
```

手工 WAL replay 流程：

```bash
cd data
rm -f wal.log snapshot.db runtime.log
../bin/kvstore 2000 master hash
```

写入数据，检查 `wal.log`，停止并重启服务，然后确认数据恢复，并确认重启回放不会让 WAL 重复增长。
