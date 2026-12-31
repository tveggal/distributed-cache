# Distributed Cache (C++20)

A small, runnable distributed in-memory key/value cache written in C++20. It is intended as a system-design and networking project: it demonstrates how independent cache processes can cooperate through sharding and replication.

## Features

- **Multiple cache nodes:** each `cache_node` process owns an independent in-memory store and listens on a TCP port.
- **Consistent-hash sharding:** the client hashes each key onto a ring containing virtual nodes. A key is routed to a stable set of cache nodes, so adding a node does not remap every key.
- **Synchronous replication:** writes and deletes are sent to the key's configured replica nodes. A write is acknowledged only when every selected replica responds successfully.
- **Read fallback:** reads try the primary replica first, then the remaining replicas if a node is unavailable or does not have the key.
- **TTL expiration:** a key can expire after a caller-specified number of milliseconds. Expiration is lazy and checked when the key is read or overwritten.
- **LRU eviction:** each node enforces a maximum item count and evicts its least recently used key when it needs room for a new key.
- **Concurrent clients:** the node accepts TCP connections and serves each connection on its own thread. The store is protected by a mutex.
- **Binary, length-prefixed TCP protocol:** keys and values can contain spaces and arbitrary bytes; the protocol does not rely on line delimiters.
- **CLI and statistics:** includes `set`, `get`, `del`, `ping`, and `stats` commands.
- **Unit tests:** tests cache operations, TTL, LRU eviction, protocol serialization, hash-ring routing, and endpoint parsing.

## Architecture

```text
               +----------------------+
               |      cache_cli       |
               |   / ClusterClient    |
               +----------+-----------+
                          |
              consistent hash ring
             +------------+------------+
             |            |            |
          primary      replica      other shard
             |            |            |
       +-----v-----+ +----v-----+ +----v-----+
       | cache_node| |cache_node| |cache_node|
       |  :7001   | |  :7002   | |  :7003   |
       +----------+ +----------+ +----------+
```

For any one key, the configured replication factor selects a subset of nodes (two by default); the remaining node(s) serve other keys. The CLI is a thin client. It does not connect through a central coordinator: it has the node list, builds the same deterministic hash ring, and routes each operation directly to the selected node(s).

### Request flow

1. The client hashes the key and finds its primary node on the consistent-hash ring.
2. It walks clockwise around the ring to choose distinct replica nodes.
3. `SET` and `DEL` are sent to all replicas. A `SET` returns success only if all selected replicas acknowledge it.
4. `GET` checks replicas in order and returns the first copy found.
5. Each node independently enforces TTL and LRU eviction.

## Requirements

- Linux or macOS (the networking layer uses POSIX sockets)
- CMake 3.16+
- A C++20 compiler (GCC 10+, Clang 12+, or a comparable compiler)

No third-party libraries are required.

## Build

From the project root:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

## Run a three-node local cluster

Start all three example nodes from the project root with:

```bash
./scripts/start_local_cluster.sh
```

The script starts nodes on ports `7001`, `7002`, and `7003`, writing logs under `logs/`. The example `config/nodes.txt` contains these endpoints. Run commands using the config file:

```bash
./build/cache_cli --nodes-file config/nodes.txt --replicas 2 set user:1001 "Alice"
./build/cache_cli --nodes-file config/nodes.txt --replicas 2 get user:1001
./build/cache_cli --nodes-file config/nodes.txt --replicas 2 del user:1001
./build/cache_cli --nodes-file config/nodes.txt ping
./build/cache_cli --nodes-file config/nodes.txt stats
```

You can also pass a node list directly:

```bash
./build/cache_cli --nodes 127.0.0.1:7001,127.0.0.1:7002,127.0.0.1:7003 --replicas 2 set session:abc "active" 30000
```

The final argument in that `set` example is a TTL of 30,000 milliseconds. Omit it, or use `0`, for a key with no expiration. Values containing spaces should be quoted in the shell.

Stop the local cluster with:

```bash
./scripts/stop_local_cluster.sh
```

You can also run each `cache_node` manually and stop it with `Ctrl+C`.

## CLI reference

```text
cache_cli --nodes HOST:PORT[,HOST:PORT...] [--replicas N] COMMAND
cache_cli --nodes-file PATH [--replicas N] COMMAND

Commands:
  set KEY VALUE [TTL_MS]   Store a value on all selected replicas.
  get KEY                  Return the first value found on a replica.
  del KEY                  Delete the key from all selected replicas.
  ping                     Check every configured node.
  stats                    Display per-node counters as JSON.
```

`--replicas` defaults to `2` and is capped at the number of configured nodes. For a single-node development setup, use `--replicas 1`.

## Design decisions and consistency behavior

### Sharding

The hash ring uses a stable 64-bit hash and 128 virtual nodes per physical node. Virtual nodes help distribute keys more evenly. The hash algorithm and node list must be identical across clients for routing to agree; changing the node list changes some key placements.

### Replication and failure handling

Writes use an **all-selected-replicas acknowledgement policy**. If one replica is down, the client reports a partial write even though another replica may already have stored the value. This avoids reporting full replication when the configured copy count was not reached, but it does not roll back successful copies.

Reads try the primary and then replicas. This provides a basic availability fallback, not consensus or linearizable consistency. There is no leader election, quorum protocol, background repair, version conflict resolution, or automatic node discovery. A stale replica can be returned after a partial write.

### Expiration and eviction

TTL is measured independently by each receiving node using a monotonic clock. Expired items are removed lazily when accessed or overwritten; there is no periodic expiration sweeper. LRU capacity is a maximum **number of items**, not a byte limit. Each node enforces its own limit independently.

### Networking

Each request is sent over TCP using a 4-byte big-endian frame length followed by a binary payload. The payload contains an operation code, key length, value length, TTL, and the key/value bytes. A connection can carry multiple request/response frames, although the current CLI opens a short-lived connection for each operation to keep the client implementation simple. The maximum frame size is 16 MiB.

## Example use as a C++ library

```cpp
#include "dcache/cluster_client.hpp"

#include <iostream>

int main() {
    const auto nodes = dcache::parse_endpoints(
        "127.0.0.1:7001,127.0.0.1:7002,127.0.0.1:7003");
    dcache::ClusterClient cache(nodes, /*replication_factor=*/2);

    const auto write = cache.set("product:42", "keyboard", /*ttl_ms=*/60000);
    if (!write.ok) {
        std::cerr << write.message << '\n';
        return 1;
    }

    const auto read = cache.get("product:42");
    if (read.ok && read.found) {
        std::cout << read.value << '\n';
    }
}
```

Link the `dcache` CMake target when embedding the client library in another CMake project.

## Repository layout

```text
include/dcache/   Public headers: client, hash ring, protocol, networking, store
src/              Reusable library implementation
apps/             cache_node server and cache_cli command-line client
tests/            Dependency-free unit tests
config/           Example local node list
scripts/          Start/stop scripts for the local three-node demo
```

## Limitations / production hardening checklist

This is a complete educational implementation of the features listed above, but it is not a production cache service. Before production use, add authentication and transport encryption, request deadlines and bounded connection pools, a bounded worker pool, byte-based memory accounting, persistence or warm-up, node health monitoring, dynamic membership, replica repair, versioning/conflict handling, quotas, metrics export, and load/fault testing. The current protocol is a project-specific protocol and is not Redis-compatible.

## License

MIT. See [LICENSE](LICENSE).
