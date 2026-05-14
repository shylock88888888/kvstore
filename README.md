# KVStore

KVStore is a lightweight C/C++ KV storage server project. It currently uses a TCP text protocol, Linux network I/O backends, multiple in-memory storage engines, WAL, Snapshot, and simple Master-Slave asynchronous replication.

The project is being refactored in small steps. The current completed step is directory cleanup plus an `engine` abstraction layer. Existing command behavior is kept compatible.

## Current Architecture

```text
client / testcase
        |
        v
TCP text protocol
        |
        v
network backend
  - Reactor: current default and recommended backend
  - Proactor: retained extension backend
  - NtyCo: retained extension backend
        |
        v
kvstore command flow
  - command parsing and execution are still mainly in src/kvstore.c
  - WAL append/replay and Snapshot logic keep their existing behavior
        |
        v
engine layer
  - unified kvs_engine_t interface
        |
        v
storage engines
  - array
  - hash
  - rbtree
  - skiplist
```

This is not yet a full protocol / dispatcher / network split. That is a later refactor target.

## Directory Layout

```text
kvstore-finish/
├── include/          public project headers
├── src/              server core source code
├── client/           client code
├── client/examples/  multi-language client examples
├── test/             test programs
├── test/assets/      test resources
├── docs/             project documentation
├── docs/legacy/      old reference material
├── scripts/          helper scripts
├── data/             runtime WAL / Snapshot data
├── bin/              build outputs
├── NtyCo/            retained coroutine backend dependency
├── Makefile
└── README.md
```

## Implemented Features

- TCP KV server.
- Linux epoll Reactor backend as the current default recommendation.
- Proactor and NtyCo network backends retained as extensions.
- In-memory storage engines: `array`, `hash`, `rbtree`, `skiplist`.
- Unified `kvs_engine_t` wrapper interface in `include/engine.h`.
- Runtime default engine selection for plain commands.
- Compatibility command prefixes for selecting a specific engine.
- WAL append and replay.
- Snapshot save/load.
- Simple Master-Slave asynchronous replication.
- `testcase` TCP test program.

## Engine Layer

The engine layer is a thin abstraction over the existing storage engines. Its design goal is to reduce direct coupling between upper command execution code and concrete storage implementations.

`include/engine.h` defines `kvs_engine_t`. It exposes common operations:

```c
int (*set)(const char *key, const char *value);
char *(*get)(const char *key);
int (*del)(const char *key);
int (*mod)(const char *key, const char *value);
int (*exists)(const char *key);
```

`src/engine.c` provides wrappers for the existing implementations:

- `array` wraps `kvs_array_*`.
- `hash` wraps `kvs_hash_*`.
- `rbtree` wraps `kvs_rbtree_*`.
- `skiplist` wraps `kvs_skiplist_*`.

The wrappers preserve existing return values and behavior. The layer does not introduce a new storage algorithm.

The interface also contains `init`, `destroy`, `dump`, and `load` function pointers. In the current step, these are reserved interface slots. Existing initialization, WAL, and Snapshot flows remain unchanged.

## Storage Engine Positioning

- `array`: baseline engine and default when no engine is selected. It is useful for compatibility and simple validation.
- `hash`: hash table based key-value engine, suitable for normal key lookup tests.
- `rbtree`: tree-based engine, useful for validating ordered tree implementation behavior.
- `skiplist`: skiplist-based engine, kept as another ordered in-memory implementation.

All four are in-memory engines. Durability is still provided by the existing WAL and Snapshot command flow.

## Commands

Plain commands use the startup-selected default engine:

```text
SET key value
GET key
DEL key
MOD key value
EXIST key
```

If no default engine is provided at startup, plain commands use `array`, preserving the old behavior.

Old command prefixes remain supported for compatibility and debugging. They force a specific engine regardless of the selected default engine:

```text
RSET / RGET / RDEL / RMOD / REXIST  -> rbtree
HSET / HGET / HDEL / HMOD / HEXIST  -> hash
SSET / SGET / SDEL / SMOD / SEXIST  -> skiplist
```

The response style remains the existing one, such as:

```text
OK
EXIST
NO EXIST
ERROR
```

## Build

Build in Linux or WSL2. Native Windows / MinGW build is not supported by the Makefile because the server uses POSIX/Linux APIs.

```bash
make clean
make
```

Select a network backend:

```bash
make BACKEND=reactor
make BACKEND=proactor
make BACKEND=ntyco
```

Build outputs are placed under `bin/`:

```text
bin/kvstore
bin/testcase
bin/obj/*.o
```

## Run

Run from `data/` if you want `wal.log` and `snapshot.db` to stay under the runtime data directory:

```bash
cd data
../bin/kvstore 2000 master
```

Select the default engine for plain commands:

```bash
cd data
../bin/kvstore 2000 master array
../bin/kvstore 2000 master hash
../bin/kvstore 2000 master rbtree
../bin/kvstore 2000 master skiplist
```

Slave mode keeps the existing argument form and can also receive a default engine:

```bash
cd data
../bin/kvstore <master_ip> 2000 slave
../bin/kvstore <master_ip> 2000 slave hash
```

## Test

Start the server first, then run testcase from the project root:

```bash
bin/testcase 127.0.0.1 2000 all-basic
bin/testcase 127.0.0.1 2000 hash-basic
bin/testcase 127.0.0.1 2000 rbtree-basic
bin/testcase 127.0.0.1 2000 skiplist-basic
```

## Next Refactor Plan

The next planned cleanup is to make boundaries clearer without changing protocol behavior:

- Split protocol parsing from command execution.
- Add a dispatcher layer responsible for calling engine, WAL, Snapshot, and replication-related command flow.
- Keep network backends focused on socket I/O, event loop, receive, and send.
- Keep Reactor, Proactor, and NtyCo available.
- Keep existing command semantics and testcase behavior unchanged.
