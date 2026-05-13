# Engine Layer

## Goal

The engine layer provides a common interface for the project's existing in-memory storage engines. It is an engineering refactor boundary: upper code can call `set`, `get`, `del`, `mod`, and `exists` through one interface without knowing whether the underlying implementation is array, hash, rbtree, or skiplist.

This layer does not add a new storage algorithm and does not change the old protocol behavior.

## Interface

`include/engine.h` defines `kvs_engine_t`:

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

The lookup entry point is:

```c
const kvs_engine_t *kvs_engine_get(const char *engine_name);
```

The current wrappers are intentionally thin. They forward calls to the existing implementation functions and preserve the existing return values.

## Current Engines

- `array`: wraps `kvs_array_set/get/del/mod/exist` and is the default when no engine is selected.
- `hash`: wraps `kvs_hash_set/get/del/mod/exist`.
- `rbtree`: wraps `kvs_rbtree_set/get/del/mod/exist`.
- `skiplist`: wraps `kvs_skiplist_set/get/del/mod/exist`.

`init`, `destroy`, `dump`, and `load` are present in the interface, but the current initialization and persistence flows still use the existing project logic. This avoids changing WAL, Snapshot, or startup behavior during this refactor step.

## Default Engine

The server can select the default engine at startup:

```bash
./bin/kvstore 2000 master array
./bin/kvstore 2000 master hash
./bin/kvstore 2000 master rbtree
./bin/kvstore 2000 master skiplist
```

If no engine is provided, plain commands use `array`, preserving old behavior:

```bash
./bin/kvstore 2000 master
```

Plain commands route to the selected default engine:

```text
SET key value
GET key
DEL key
MOD key value
EXIST key
```

## Compatibility Prefixes

Old explicit engine prefixes remain supported:

```text
RSET/RGET/RDEL/RMOD/REXIST -> rbtree
HSET/HGET/HDEL/HMOD/HEXIST -> hash
SSET/SGET/SDEL/SMOD/SEXIST -> skiplist
```

These prefixes are useful for compatibility with existing tests and for debugging a specific engine even when the default engine is different.

## Design Notes

The current architecture still has protocol parsing and command execution inside `kvstore.c`. The engine layer reduces direct dependency on concrete CRUD functions, but it is not yet a full dispatcher/protocol split.

A future cleanup can move responsibilities toward:

```text
protocol -> dispatcher -> engine
```

In that structure, protocol parsing would produce command objects, dispatcher would decide which engine to call, and the engine layer would remain the storage interface boundary.
