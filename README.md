# KVStore

KVStore is a lightweight C KV storage server built around TCP text commands and multiple Linux Network I/O Backends. The current implementation supports Reactor, Proactor, and NtyCo backends, multiple in-memory storage engines, WAL, Snapshot, and simple Master-Slave replication.

The project is being refactored in small engineering steps. The current engine layer introduces a unified `kvs_engine_t` interface while keeping the old command format and compatibility prefixes.

## Features

- TCP KV server with Linux epoll Reactor as the default backend.
- Optional Proactor backend based on `io_uring`.
- Optional NtyCo coroutine backend.
- Unified engine interface for Array, Hash, RBTree, and SkipList wrappers.
- Runtime default engine selection for plain `SET/GET/DEL/MOD/EXIST` commands.
- Compatibility command prefixes for forcing a specific engine.
- WAL append and replay.
- Snapshot save/load.
- Simple Master-Slave asynchronous replication.
- End-to-end TCP testcase program.
- Multi-language client examples.

## Directory Layout

```text
kvstore-finish/
├── include/
│   ├── engine.h
│   ├── kvstore.h
│   └── server.h
├── src/
│   ├── engine.c
│   ├── kvstore.c
│   ├── reactor.c
│   ├── proactor.c
│   ├── ntyco.c
│   ├── kvs_array.c
│   ├── kvs_hash.c
│   ├── kvs_rbtree.c
│   ├── kvs_skiptable.c
│   ├── wal.c
│   ├── snapshot.c
│   └── memloop.c
├── client/examples/
├── test/assets/
├── docs/
│   ├── engine.md
│   └── legacy/
├── scripts/
├── data/
├── bin/
├── NtyCo/
├── Makefile
└── README.md
```

## Engine Layer

The engine layer is a thin abstraction over the existing storage implementations. Its goal is to let upper code call a common interface instead of directly depending on a specific array, hash, rbtree, or skiplist function.

`include/engine.h` defines `kvs_engine_t` with common operations:

```c
set / get / del / mod / exists
```

`src/engine.c` currently wraps the existing implementations without changing their data structures or return semantics:

- `array` wraps `kvs_array_*`.
- `hash` wraps `kvs_hash_*`.
- `rbtree` wraps `kvs_rbtree_*`.
- `skiplist` wraps `kvs_skiplist_*`.

The `dump` and `load` function pointers exist in the interface, but persistence still follows the existing WAL/Snapshot path. They are reserved for later cleanup.

## Build

Build in Linux or WSL2. Native Windows/MinGW is intentionally blocked by the Makefile because the server uses POSIX/Linux headers and APIs.

```bash
make clean
make
```

Select another Network I/O Backend:

```bash
make BACKEND=reactor
make BACKEND=proactor
make BACKEND=ntyco
```

Build outputs:

```text
bin/kvstore
bin/testcase
bin/obj/*.o
```

## Run

Run from `data/` if you want WAL and Snapshot files to remain under `data/`:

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

If no engine is provided, the default is `array`, preserving the original behavior for plain commands.

Slave mode keeps the existing role arguments and may also receive a default engine:

```bash
cd data
../bin/kvstore <master_ip> 2000 slave
../bin/kvstore <master_ip> 2000 slave hash
```

## Protocol And Compatibility

Plain commands use the startup-selected default engine:

```text
SET key value
GET key
DEL key
MOD key value
EXIST key
```

Compatibility prefixes are still supported and force a specific engine regardless of the default engine:

```text
RSET/RGET/RDEL/RMOD/REXIST -> rbtree
HSET/HGET/HDEL/HMOD/HEXIST -> hash
SSET/SGET/SDEL/SMOD/SEXIST -> skiplist
```

The plain `SET/GET/DEL/MOD/EXIST` commands default to `array` when no engine is selected. Their response semantics remain unchanged: `OK`, `EXIST`, `NO EXIST`, or `ERROR`.

Long values use the existing length protocol:

```text
SET article 25\r\n
hello
kvstore
world
```

## Engine Positioning

- `array`: simple baseline engine, useful for compatibility and basic validation.
- `hash`: expected default choice for normal key-value lookup workloads.
- `rbtree`: ordered tree implementation, useful for validating tree-based behavior.
- `skiplist`: probabilistic ordered structure kept as an additional engine implementation.

These are in-memory engines. Persistence is still provided by WAL and Snapshot around the command flow.

## Persistence And Replication

WAL, Snapshot, and Master-Slave replication behavior are unchanged by the engine abstraction. Runtime data such as `wal.log` and `snapshot.db` should stay under `data/` by starting the server from that directory.

## Testing

```bash
bin/testcase 127.0.0.1 2000 all-basic
bin/testcase 127.0.0.1 2000 hash-basic
bin/testcase 127.0.0.1 2000 rbtree-basic
bin/testcase 127.0.0.1 2000 skiplist-basic
```

You can also start with a non-array default engine and test plain commands through `raw` mode:

```bash
bin/testcase 127.0.0.1 2000 raw "SET name zhou" "OK\r\n"
bin/testcase 127.0.0.1 2000 raw "GET name" "zhou\r\n"
```

## Next Refactor Direction

- Move command execution into a dedicated dispatcher layer.
- Split protocol parsing and response formatting out of `kvstore.c`.
- Route WAL/Snapshot persistence through cleaner engine-facing hooks where appropriate.
- Keep Network I/O Backends focused on socket, event loop, recv, and send responsibilities.
