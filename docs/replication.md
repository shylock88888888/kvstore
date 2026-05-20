# 复制

KVStore v1.0 Core 包含单 Master-Slave 异步复制。

它没有实现 Raft、自动选主、故障切换或强一致。

## 启动

Master：

```bash
./bin/kvstore 2000 master hash
```

Slave：

```bash
./bin/kvstore 127.0.0.1 2000 slave hash
```

Master 和 Slave 都可以传 engine 参数。

## 当前行为

- Master 接收客户端写命令。
- Master 把成功写命令转发给 Slave。
- Slave 回放收到的命令。
- 初始同步先发送 `RESETALL`，再发送 `kvs_engine_dump_all()` 产生的记录。

## 边界

当前复制是简化实现：

- 单 master；
- 单 slave；
- 异步命令转发；
- 没有 quorum；
- 没有 consensus；
- 没有自动故障切换；
- 没有多副本一致性协议。

## 测试方式

自动冒烟测试：

```bash
scripts/test_replication.sh 2000 hash
```

脚本会启动 master，向 `array/hash/rbtree/skiplist` 写入数据，启动 slave，验证 full sync 和一次增量写入。验证方式是让 slave 保存 snapshot，然后检查 slave snapshot 是否包含预期记录。

手工流程：

终端 1：

```bash
cd data
rm -f wal.log snapshot.db runtime.log
../bin/kvstore 2000 master hash
```

终端 2：

```bash
mkdir -p /tmp/kvstore-slave-data
cd /tmp/kvstore-slave-data
/path/to/kvstore-finish/bin/kvstore 127.0.0.1 2000 slave hash
```

终端 3：

```bash
cd /path/to/kvstore-finish
bin/testcase 127.0.0.1 2000 raw "SET repl_key repl_value"
bin/testcase 127.0.0.1 2000 raw "HSET repl_hkey repl_hvalue"
```

预期结果：

- master 继续运行；
- slave 继续运行；
- 两边终端没有复制错误；
- 如果用 `SIGINT` 停止 slave，slave 的 snapshot 应包含 full sync 和增量写入记录。
