# 架构

KVStore v1.0 Core 采用小型分层架构，目标是让网络、协议解析、命令执行和存储引擎边界更清楚。

## 分层总览

```text
Network Backend
        |
        v
Protocol
        |
        v
Dispatcher
        |
        v
Engine
        |
        v
Concrete Engines
```

展开后：

```text
client / testcase / benchmark_client
        |
        v
Reactor / Proactor / NtyCo
        |
        v
protocol_parse_command() / protocol_parse_length_header()
        |
        v
kvs_dispatch_command_from()
        |
        v
kvs_engine_t
        |
        v
array / hash / rbtree / skiplist
```

持久化和复制挂在命令路径旁边：

```text
WAL append/replay
Snapshot save/load
Master-Slave async replication
```

## Network Backend

文件：

```text
src/reactor.c
src/proactor.c
src/ntyco.c
```

职责：

- 接收客户端连接；
- 接收请求字节流；
- 发送响应字节流；
- 管理各自的 event loop 或 coroutine 流程；
- 调用统一的命令处理入口。

边界：

- 不直接调用具体存储引擎；
- 不负责命令执行语义；
- 主要关注网络 I/O。

Reactor 是当前默认推荐后端。Proactor 和 NtyCo 作为扩展后端保留。

## Protocol

文件：

```text
include/protocol.h
src/protocol.c
```

职责：

- 解析命令名；
- 解析 key/value 字段；
- 解析 length-style 命令头；
- 填充 `command_t`；
- 提供命令类型判断辅助函数。

Protocol 不调用 engine，不写 WAL，不保存 Snapshot，不发送复制消息，也不操作 socket。

## Dispatcher

文件：

```text
include/dispatcher.h
src/dispatcher.c
```

职责：

- 接收 `command_t`；
- 选择目标 engine；
- 调用 `kvs_engine_t`；
- 格式化响应字符串；
- 保持旧命令前缀路由；
- 识别请求来源。

请求来源：

```text
REQUEST_FROM_CLIENT
REQUEST_FROM_WAL
REQUEST_FROM_SNAPSHOT
REQUEST_FROM_REPLICATION
```

## Engine

文件：

```text
include/engine.h
src/engine.c
```

职责：

- 暴露 `kvs_engine_t`；
- 包装 array/hash/rbtree/skiplist 的 CRUD 操作；
- 让 dispatcher 不直接依赖具体存储结构。

Engine 层目前是对已有内存数据结构的薄包装。

## Persistence

文件：

```text
src/wal.c
src/snapshot.c
```

WAL replay 走 protocol/dispatcher 路径。Snapshot save/load 使用 engine 的 `dump/load`。Master full sync 也复用相同的 engine dump 记录格式，并在发送前先发 `RESETALL`。

## Replication

当前复制是单 Master-Slave 异步复制。它转发成功写命令，但不提供强一致、Raft、自动故障切换或多副本一致性协议。
