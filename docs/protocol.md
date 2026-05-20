# 协议

Protocol 层负责把请求文本解析成 `command_t`，不执行命令。

## 文件

```text
include/protocol.h
src/protocol.c
```

## 普通命令

普通命令走启动时选择的默认 engine：

```text
SET key value
GET key
DEL key
MOD key value
EXIST key
```

## 兼容命令

Array：

```text
ASET key value
AGET key
ADEL key
AMOD key value
AEXIST key
```

Hash：

```text
HSET key value
HGET key
HDEL key
HMOD key value
HEXIST key
```

RBTree：

```text
RSET key value
RGET key
RDEL key
RMOD key value
REXIST key
```

SkipList：

```text
SSET key value
SGET key
SDEL key
SMOD key value
SEXIST key
```

## 路由规则

Protocol 只识别命令类型，实际路由由 dispatcher 执行：

```text
普通命令      -> 默认 engine
A* commands  -> array
H* commands  -> hash
R* commands  -> rbtree
S* commands  -> skiplist
```

例如 `HGET key` 不会查询默认 engine，它只查询 hash。

## Length-Style Value

项目也支持带 value 长度的命令格式。相关解析函数是：

```text
protocol_parse_length_header()
```

它解析带显式 value 长度的命令头。

## 响应

Protocol 不生成最终响应。Dispatcher 当前生成这些响应：

```text
OK
ERROR
EXIST
NO EXIST
<value>
```

## 边界

Protocol 不做这些事：

- 不调用 `kvs_engine_t`；
- 不调用具体 engine 函数；
- 不写 WAL；
- 不加载 Snapshot；
- 不发送复制消息；
- 不操作 socket 或 event loop。
