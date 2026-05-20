# Engine

Engine 层在已有内存存储实现之上提供统一接口。

## 文件

```text
include/engine.h
src/engine.c
```

## kvs_engine_t

`kvs_engine_t` 是 dispatcher 使用的统一接口：

```c
typedef struct kvs_engine {
    const char *name;

    int (*init)(void);
    int (*destroy)(void);

    int (*set)(const char *key, const char *value);
    char *(*get)(const char *key);
    int (*del)(const char *key);
    int (*mod)(const char *key, const char *value);
    int (*exists)(const char *key);

    int (*dump)(FILE *fp);
    int (*load)(FILE *fp);
} kvs_engine_t;
```

查找 engine：

```c
const kvs_engine_t *kvs_engine_get(const char *engine_name);
```

当前主要操作：

```text
set / get / del / mod / exists
```

`dump/load` 用于 Snapshot save/load 和 Master full sync。每个具体 engine 负责序列化和恢复自己的数据空间。Array dump 使用 `ASET` 记录；旧的 `SET` array 记录仍可兼容加载。

## 默认 Engine

启动示例：

```bash
./bin/kvstore 2000 master array
./bin/kvstore 2000 master hash
./bin/kvstore 2000 master rbtree
./bin/kvstore 2000 master skiplist
```

如果不传 engine：

```bash
./bin/kvstore 2000 master
```

默认 engine 是 `array`。

普通命令使用当前默认 engine：

```text
SET / GET / DEL / MOD / EXIST
```

## 各 Engine 定位

- `array`：基础兼容 engine，也是默认启动行为。
- `hash`：hash table 实现。
- `rbtree`：red-black tree 实现。
- `skiplist`：skiplist 实现。

所有 engine 当前都是内存实现。

## 独立数据空间

不同 engine 的数据空间相互独立。默认 engine 为 `array` 时：

```text
SET key value      -> 写入 array
HGET key           -> 查询 hash，返回 NO EXIST
GET key            -> 查询 array，返回 value
```

类似地：

```text
HSET key hv        -> 写入 hash
GET key            -> 查询默认 engine
HGET key           -> 查询 hash
```

## 旧前缀的作用

前缀命令用于兼容和调试：

```text
A* -> array
H* -> hash
R* -> rbtree
S* -> skiplist
```

它们也适合 Snapshot/full-sync 记录，因为前缀能明确表示目标 engine。测试启动时默认 engine 时，请使用普通命令。
