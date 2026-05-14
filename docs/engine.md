# Engine Layer

This document describes the current `engine` layer in KVStore. It reflects the completed refactor step only; it does not describe a new storage engine or a full protocol/dispatcher split.

## Design Goal

The engine layer provides one common interface for the existing in-memory storage engines:

- `array`
- `hash`
- `rbtree`
- `skiplist`

Before this step, upper command code needed to call concrete functions such as `kvs_array_set`, `kvs_hash_set`, or `kvs_rbtree_set` directly. The new layer lets upper code call a `kvs_engine_t` interface instead.

The goal is:

- keep existing behavior unchanged;
- keep old commands compatible;
- make later dispatcher/protocol cleanup easier;
- avoid changing WAL, Snapshot, replication, or network backend behavior in this step.

## Interface

`include/engine.h` defines:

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

Lookup is done through:

```c
const kvs_engine_t *kvs_engine_get(const char *engine_name);
```

Current command execution uses the CRUD part of the interface:

```text
set / get / del / mod / exists
```

The `init`, `destroy`, `dump`, and `load` fields are present for the interface shape, but current startup, shutdown, WAL, and Snapshot paths still use the existing project logic.

## Current Wrappers

`src/engine.c` contains thin wrappers:

```text
array    -> kvs_array_set/get/del/mod/exist
hash     -> kvs_hash_set/get/del/mod/exist
rbtree   -> kvs_rbtree_set/get/del/mod/exist
skiplist -> kvs_skiplist_set/get/del/mod/exist
```

These wrappers do not change data structures, ownership rules, or return semantics. They only adapt the existing functions to the common `kvs_engine_t` shape.

## Default Engine

The server can select the default engine at startup:

```bash
./bin/kvstore 2000 master array
./bin/kvstore 2000 master hash
./bin/kvstore 2000 master rbtree
./bin/kvstore 2000 master skiplist
```

If no engine is passed, the default is `array`:

```bash
./bin/kvstore 2000 master
```

Plain commands use the default engine:

```text
SET key value
GET key
DEL key
MOD key value
EXIST key
```

This keeps the old default behavior while allowing the same plain command set to target another engine at startup.

## Compatibility Prefixes

Old engine-specific prefixes are still supported. They force a target engine and ignore the startup-selected default:

```text
RSET / RGET / RDEL / RMOD / REXIST  -> rbtree
HSET / HGET / HDEL / HMOD / HEXIST  -> hash
SSET / SGET / SDEL / SMOD / SEXIST  -> skiplist
```

These prefixes are kept for compatibility with older tests and for debugging individual engines.

There is no separate `A*` prefix for `array`. Use plain commands with the default engine set to `array`.

## Engine Positioning

`array` is the baseline compatibility engine. It remains the default when no engine argument is provided.

`hash` is the hash table implementation and is useful for normal key-value lookup validation.

`rbtree` is the red-black tree implementation and remains available through both the default engine mechanism and the `R*` compatibility commands.

`skiplist` is the skiplist implementation and remains available through both the default engine mechanism and the `S*` compatibility commands.

All engines are currently in-memory implementations. WAL and Snapshot are outside the engine wrappers in the current architecture.

## Relationship To Other Layers

Current state:

```text
network backend -> kvstore.c protocol/command flow -> kvs_engine_t -> concrete engine
```

Network backends are responsible for network I/O. They should stay focused on socket operations, event loops, receive, and send.

The current default and recommended backend is Reactor. Proactor and NtyCo remain in the project as extension backends.

## Later Refactor Direction

A future step can split the current `kvstore.c` command flow into clearer layers:

```text
network backend -> protocol -> dispatcher -> engine
```

Planned responsibilities:

- `protocol`: parse wire commands and validate command shape.
- `dispatcher`: decide which engine to call and keep WAL/Snapshot/replication command behavior in the right place.
- `engine`: provide storage operations through `kvs_engine_t`.
- `network backend`: handle only network I/O.

That later split should preserve existing command semantics and testcase behavior.
