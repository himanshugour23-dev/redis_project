# my_redis_server

A lightweight Redis-compatible in-memory data store written in C++17. It speaks the Redis Serialization Protocol (RESP) over plain TCP, supports strings, lists and hashes, handles many clients at once, persists to disk, and has a **pluggable eviction engine** with five cache policies (LRU, approximate LRU, LFU, approximate LFU, W-TinyLFU) that were benchmarked on 1M-key traces.

- **Binary:** `my_redis_server`
- **Default port:** 6379
- **Works with:** `redis-cli`, `redis-benchmark`, `nc`

## Contents

1. [Features](#features)
2. [Quick start](#quick-start)
3. [Supported commands](#supported-commands)
4. [Eviction engine](#eviction-engine)
5. [Results](#results)
6. [Reproduce everything](#reproduce-everything)
7. [Docker](#docker)
8. [Design and architecture](#design-and-architecture)
9. [Limitations](#limitations)
10. [Repository structure](#repository-structure)
11. [References](#references)

---

## Features

- RESP parser (inline and array formats), thread-per-connection concurrency
- Strings, lists, hashes, key expiry (`EXPIRE`)
- Snapshot persistence to `dump.my_rdb`
- `maxmemory` limit with byte-level accounting for string keys
- Five eviction policies, switchable at startup with a command-line argument
- Unit tests, a 1M-key trace-replay simulator, parameter sweeps, a real-server benchmark and plotting scripts
- Dockerfile and docker-compose with a persistent volume

---

## Quick start

You need a C++17 compiler and `make`.

```bash
git clone https://github.com/himanshugour23-dev/redis_project.git
cd redis_project
make                      # builds ./my_redis_server
```

Or compile by hand:

```bash
g++ -std=c++17 -O2 -pthread -Iinclude src/*.cpp -o my_redis_server
```

Run it:

```bash
./my_redis_server [port] [maxmemory-bytes] [policy]
```

| Argument | Default | Meaning |
|---|---|---|
| `port` | `6379` | TCP port |
| `maxmemory-bytes` | `0` (unlimited) | Memory budget for string keys (key bytes + value bytes) |
| `policy` | `wtinylfu` | `lru`, `approx-lru`, `lfu`, `approx-lfu` or `wtinylfu` |

Examples:

```bash
./my_redis_server                              # port 6379, no limit, wtinylfu
./my_redis_server 6380 20000000 lru            # 20 MB limit, LRU eviction
./my_redis_server 6380 20000000 banana         # prints "Unknown policy" and exits
```

On start it prints the active settings, for example:

```
maxMemory = 20000000 bytes, policy = lru
```

Talk to it from another terminal:

```bash
redis-cli -p 6380 PING
redis-cli -p 6380 SET greeting hello
redis-cli -p 6380 GET greeting
```

or without `redis-cli`:

```bash
nc localhost 6380
```

### Persistence

The database is saved to `dump.my_rdb` every 300 seconds by a background thread and loaded again at startup. Press `Ctrl+C` for a graceful shutdown. See [Limitations](#limitations) for what happens on `docker stop`.

---

## Supported commands

### Common
| Command | Description |
|---|---|
| `PING` | returns `PONG` |
| `ECHO <msg>` | returns `<msg>` |
| `FLUSHALL` | clear all data |

### Key / value
| Command | Description |
|---|---|
| `SET <key> <value>` | store a string |
| `GET <key>` | retrieve a string or nil |
| `KEYS *` | list all keys |
| `TYPE <key>` | `string`, `list`, `hash` or `none` |
| `DEL <key>` / `UNLINK <key>` | delete a key |
| `EXPIRE <key> <seconds>` | set a TTL |
| `RENAME <old> <new>` | rename a key |

### Lists
| Command | Description |
|---|---|
| `LGET <key>` | all elements |
| `LLEN <key>` | length |
| `LPUSH` / `RPUSH <key> <v1> [v2 ...]` | push one or more elements |
| `LPOP` / `RPOP <key>` | pop one element |
| `LREM <key> <count> <value>` | remove occurrences |
| `LINDEX <key> <index>` | get an element |
| `LSET <key> <index> <value>` | set an element |

### Hashes
| Command | Description |
|---|---|
| `HSET <key> <field> <value>` | set a field |
| `HGET <key> <field>` | get a field |
| `HEXISTS <key> <field>` | does the field exist |
| `HDEL <key> <field>` | delete a field |
| `HLEN <key>` | number of fields |
| `HKEYS <key>` / `HVALS <key>` | all fields / all values |
| `HGETALL <key>` | all field/value pairs |
| `HMSET <key> <f1> <v1> [f2 v2 ...]` | set several fields |

---

## Eviction engine

When `maxmemory` is set and a `SET` pushes the used bytes over the limit, the server asks the active policy which key to evict, removes it, and repeats until it is back under the limit. All policies implement one small interface (`include/EvictionPolicy.h`): `onInsert`, `onAccess`, `onRemove`, `evict`, `clear`.

| Policy | Idea |
|---|---|
| `lru` | Exact LRU: doubly linked list plus hash map, O(1) per operation |
| `approx-lru` | Redis-style: a 24-bit clock per key, sample 5 random keys, keep an eviction pool, evict the oldest |
| `lfu` | Exact LFU: frequency buckets, O(1) per operation |
| `approx-lfu` | Redis-style: 8-bit Morris (logarithmic) counter plus a 16-bit decay clock, sample 5 keys |
| `wtinylfu` | Window TinyLFU: small LRU window, segmented LRU main area, and a compact frequency filter that decides admission |

### How W-TinyLFU works

```mermaid
flowchart LR
    N[New key] --> W[Window LRU<br/>about 1% of keys]
    W -- "oldest key becomes candidate" --> P[Probation LRU]
    P -- "hit again: promote" --> PR[Protected LRU<br/>about 80% of main]
    PR -- "over limit: demote oldest" --> P
    F[(TinyLFU filter<br/>doorkeeper + count-min sketch)]
    P -- "candidate vs oldest in probation:<br/>lower frequency is evicted" --> E[Evicted]
    F -. "frequency estimates" .-> P
```

- **Window:** every new key enters a tiny LRU first, so bursty new keys get a fair chance.
- **Duel:** when the cache is full, the key leaving the window (the candidate) is compared with the oldest key of the main area. The one with the lower estimated frequency is evicted, and ties go against the candidate.
- **TinyLFU filter:** a doorkeeper (a small Bloom filter that absorbs one-hit wonders) plus a Count-Min Sketch of 4-bit-style counters (4 rows, values 0 to 15, estimate = minimum over rows).
- **Aging:** after `10 x expectedEntries` recorded accesses, every counter is halved and the doorkeeper is cleared, so old popularity fades.
- **Cost:** every operation is O(1).

---

## Results

All numbers below come from the simulator in `tools/bench_full.cpp` (1M keys, 5M requests, one seeded run per trace unless noted) and from `redis-benchmark` against the real server. Raw data is in [`results/`](results/).

Traces:

- `zipf-0.60`, `zipf-0.80`, `zipf-0.99`, `zipf-1.20`: stable skewed popularity (higher alpha = more skew)
- `scan`: Zipf 0.99 where 20% of requests are one-time keys
- `shift`: Zipf 0.99 where the hot set moves to different keys 10 times

Cache sizes: 0.1%, 0.5%, 1%, 2%, 5% and 10% of the keyspace.

### Hit ratio versus cache size

![Hit ratio vs cache size](results/hit_ratio_vs_size.png)

### Hit ratio versus skew (cache = 5% of keyspace)

![Hit ratio vs skew](results/hit_ratio_vs_skew.png)

### Gain over LRU (cache = 5% of keyspace)

![Gain over LRU](results/gain_over_lru.png)

Hit-ratio gain over LRU, in percentage points, at a 5% cache:

| Trace | ApproxLFU | LFU | W-TinyLFU |
|---|---|---|---|
| zipf-0.60 | +5.4 | +6.6 | **+9.0** |
| zipf-0.80 | +6.2 | +7.6 | **+9.2** |
| zipf-0.99 | +3.2 | +4.4 | **+4.8** |
| zipf-1.20 | +0.4 | +0.8 | +0.8 |
| scan | +3.9 | +5.6 | **+6.2** |
| shift | -2.4 | -22.1 | -4.2 |

W-TinyLFU gain over LRU by cache size:

| Cache size | 0.1% | 0.5% | 1% | 2% | 5% | 10% |
|---|---|---|---|---|---|---|
| zipf-0.99 | +9.9 | +8.6 | +7.7 | +6.7 | +4.8 | +3.1 |
| scan | +9.7 | +8.9 | +8.4 | +7.7 | +6.2 | +4.7 |
| shift | +9.3 | +5.6 | +2.6 | -1.0 | -4.2 | -6.3 |

What the data shows:

- Frequency-based policies beat recency-based ones on skewed and scan traffic. The gain is largest at small caches and moderate skew, and shrinks to almost nothing at Zipf 1.2, where the hot set is small enough to fit in any cache.
- W-TinyLFU is best or tied for best on every trace except `shift`.
- Plain LFU collapses when popularity moves (22 points below LRU at a 5% cache), because stale hot keys never leave. W-TinyLFU's aging prevents the collapse, but it still loses to LRU on `shift` once the cache is 2% or larger. A likely cause is that the filter halves its counters only every `10 x capacity` accesses, which is slow compared with the phase length at large caches. This has not been tested yet.
- Approximate LRU with 5 samples is within 0.13 points of exact LRU on Zipf 0.99.

### Parameter sweeps (approximate policies)

![Parameter sweeps](results/sweeps.png)

| Knob | Stable traffic (zipf-0.99) | Shifting traffic |
|---|---|---|
| ApproxLRU samples 1, 5, 20 | 0.670, 0.700, 0.702 | 0.652, 0.685, 0.686 |
| ApproxLFU samples 1, 3, 5, 20 | 0.670, 0.732, 0.733, 0.734 | 0.652, 0.665, 0.662, 0.661 |
| ApproxLFU logFactor 1, 10, 100 | 0.741, 0.733, 0.730 | 0.651, 0.662, 0.671 |
| ApproxLFU decay (requests per "minute") 1k, 100k, 1M | 0.671, 0.709, 0.733 | 0.654, 0.688, 0.662 |

Reading it: sampling more than about 5 keys adds nothing. Counter growth speed and decay speed trade stable-traffic hit ratio against shifting-traffic hit ratio, so the best setting depends on the workload. The simulator uses 1,000,000 requests per decay "minute" for ApproxLFU.

### Policy speed in the simulator (single thread, zipf-0.99, 5% cache)

![Throughput](results/throughput.png)

| Policy | Mops/s | Hit ratio |
|---|---|---|
| LRU | 4.12 | 0.7016 |
| ApproxLRU-5 | 1.74 | 0.7003 |
| LFU | 2.51 | 0.7458 |
| ApproxLFU-5 | 1.79 | 0.7332 |
| W-TinyLFU | 2.83 | 0.7500 |

The approximate policies are slower per operation here, because sampling and the eviction pool cost more than a list splice. Runs of the same policy varied by 15 to 20%, so treat close values as ties. Their theoretical advantage (no shared-list write on every `GET`) only shows with many threads, and this test is single-threaded.

### Real server under maxmemory eviction

Setup: 20 MB `maxmemory`, 50 concurrent clients, 1M requests per test, random keys from a 1M keyspace, 32-byte values, median of 3 runs.

| Policy | SET req/s | GET req/s |
|---|---|---|
| lru | 52,482 | 55,698 |
| approx-lru | 55,288 | 56,990 |
| lfu | 55,922 | 50,368 |
| approx-lfu | 49,608 | 57,978 |
| wtinylfu | 51,329 | 55,469 |

- Every policy held exactly **416,666 keys** resident, which is `20,000,000 / 48` bytes per entry (16-byte key + 32-byte value). So the memory accounting is exact under concurrent load.
- Throughput is about 50 to 58k requests per second for every policy, and the differences are inside run-to-run noise. The policy costs well under 2% of a request, because sockets, parsing and the global mutex dominate (about 18 microseconds per request).
- `redis-benchmark` picks keys uniformly, so every policy gets the same hit ratio there. Use the simulator for hit ratio.
- These numbers are not comparable to real Redis. This server uses thread-per-connection with one global mutex.

---

## Reproduce everything

Every step below can be run by anyone who clones the repo. Run commands from the project root. Each section is independent.

### 0. Requirements

```bash
sudo apt install g++ make redis-tools python3-pip     # Debian / Ubuntu / WSL
pip install pandas matplotlib                          # only for plotting
```

`redis-tools` provides `redis-cli` and `redis-benchmark`. Docker is only needed for the Docker section.

### 1. Build and smoke test

```bash
make rebuild
./my_redis_server 9100 20000000 lru       # should print: maxMemory = 20000000 bytes, policy = lru
```

Stop it with `Ctrl+C`. In a second terminal, while it runs:

```bash
redis-cli -p 9100 SET a 1
redis-cli -p 9100 GET a
```

### 2. Functional test script

```bash
./my_redis_server 6379 &       # use another port if 6379 is busy, and edit the port in the script
bash test_all.sh
```

`test_all.sh` exercises key/value, list and hash commands end to end.

### 3. Unit tests (with sanitizers)

Each `tests/test_*.cpp` is a standalone program for one policy (approximate LRU, LFU, approximate LFU, W-TinyLFU).

```bash
for t in tests/test_*.cpp; do
  n=/tmp/$(basename "$t" .cpp)
  g++ -std=c++17 -g -O1 -fsanitize=address,undefined -Iinclude "$t" -o "$n" && "$n"
done
```

If a test needs extra source files, the build command is in the comment at the top of that test file.

### 4. Hit-ratio simulator

The simulator replays a request trace against a policy without any networking, so it isolates the algorithm.

```bash
g++ -std=c++17 -O2 -pthread tools/bench_full.cpp -o bench_full

# quick check first (under a minute)
./bench_full hit 100000 500000
head results_full.csv

# full run: 1M keys, 5M requests, all cores (several minutes)
./bench_full hit               # writes results_full.csv
./bench_full sweep             # writes sweep.csv
./bench_full perf              # writes perf.csv (single-threaded speed)
```

Usage: `./bench_full hit|perf|sweep [keyspace] [requests] [policy]`. Run `perf` last and without a policy name, so `perf.csv` holds all five rows. For stable speed numbers, run it three times and take the median.

Output columns: `results_full.csv` has `trace,policy,cap_pct,capacity,hit_ratio`; `sweep.csv` has `sweep,trace,value,hit_ratio`; `perf.csv` has `policy,mops,hit_ratio`.

### 5. Make the graphs

```bash
python3 tools/plot_results.py
```

It writes `hit_ratio_vs_size.png`, `hit_ratio_vs_skew.png`, `gain_over_lru.png`, `sweeps.png` and `throughput.png`. To keep the repo tidy, move the outputs into `results/`:

```bash
mkdir -p results
mv results_full.csv sweep.csv perf.csv *.png results/
```

### 6. Real-server throughput

```bash
make rebuild                   # plain build, no sanitizers
pkill -9 my_redis_server; sleep 1
sed -i 's/\r$//' tools/bench_server.sh && chmod +x tools/bench_server.sh
./tools/bench_server.sh        # about 8 to 12 minutes
cat server_bench.txt
```

The script starts one server per policy on port 9100 with a 20 MB limit, runs `redis-benchmark` three times per policy, and records the number of resident keys. Do not start your own server on port 9100 first, and do not press `Ctrl+C` while it runs.

What to check in the output:

- Every policy has three runs. A line starting with `!!` means the server did not start with that policy.
- `keys resident` should be about 416,666. About 1,000,000 means eviction is not running.

### 7. Optional: check a single policy by hand

```bash
./my_redis_server 9100 20000000 wtinylfu &
redis-benchmark -p 9100 -c 50 -n 1000000 -r 1000000 -d 32 -t set,get -q
redis-cli -p 9100 KEYS '*' | wc -l
pkill my_redis_server
```

---

## Docker

The Dockerfile is a two-stage build on `debian:bookworm-slim`. The runtime image runs as a non-root user and stores `dump.my_rdb` in a volume.

```bash
docker compose up -d --build
redis-cli -p 6379 SET a 1
redis-cli -p 6379 GET a
docker compose logs miniredis      # should show: maxMemory = 268435456 bytes, policy = wtinylfu
docker compose down
```

If port 6379 is already in use on your machine, pick another host port. The container still listens on 6379 inside:

```bash
HOST_PORT=6380 docker compose up -d --build
redis-cli -p 6380 SET a 1
HOST_PORT=6380 docker compose down
```

Defaults in `docker-compose.yml`: 256 MB `maxmemory`, policy `wtinylfu`, container memory limit 768 MB, published on `127.0.0.1` only (the server has no authentication). To change the policy or memory budget, edit the `command:` line, for example `["6379", "134217728", "lru"]`.

The 768 MB container limit is about 3 times `maxmemory` on purpose: memory accounting counts only key and value bytes, while the real process also pays for map nodes, string overhead and policy metadata. Measure with `docker stats` under load before choosing production numbers.

---

## Design and architecture

- **Concurrency:** each client connection runs in its own `std::thread`.
- **Synchronization:** one `std::mutex db_mutex` guards all in-memory stores.
- **Data stores:**
  - `kv_store` (`unordered_map<string,string>`) for strings
  - `list_store` (`unordered_map<string,vector<string>>`) for lists
  - `hash_store` (`unordered_map<string,unordered_map<string,string>>`) for hashes
- **Expiration:** lazy purging on access via `purgeExpired()`, plus a TTL map `expiry_map`.
- **Eviction:** `RedisDatabase` owns a `std::unique_ptr<EvictionPolicy>`. `SET`, `GET`, `DEL` and `EXPIRE` notify the policy, and `evictIfNeeded()` evicts until `used_memory <= maxmemory`.
- **Memory accounting:** `used_memory` is the sum of key length plus value length for string entries.
- **Persistence:** a simplified RDB-style text snapshot in `dump.my_rdb`, written every 300 seconds and loaded at startup.
- **Singleton:** `RedisDatabase::getInstance()` provides the one shared instance.
- **RESP parsing:** a custom parser in `RedisCommandHandler` handles inline and array formats.

See `Concepts,UseCases&Tests.md` for the underlying concepts (TCP sockets, RESP, data structures) and real-world use cases for each command.

---

## Limitations

- **Eviction covers string keys only.** Lists and hashes are not tracked by the memory accounting or the policies, so they are never evicted and do not count towards `maxmemory`.
- **Memory accounting is approximate.** It counts key and value bytes only. Real memory use is several times higher.
- **Performance ceiling.** Thread-per-connection with one global mutex. Fine for hundreds to a few thousand requests per second per core; not a replacement for real Redis.
- **No authentication or TLS.** Do not expose the port publicly. Docker publishes it on `127.0.0.1` only.
- **Shutdown persistence.** Data is dumped every 300 seconds and on `Ctrl+C`. In testing, `docker compose down` took about 10 seconds, which suggests the container's SIGTERM is not handled and Docker force-kills it. Writes since the last dump can be lost that way.
- **Switching policy needs a restart.** The policy is chosen at startup. A live switch loses all recency and frequency history.
- **W-TinyLFU on shifting popularity.** It loses to LRU on the `shift` trace when the cache is 2% of the keyspace or larger (see [Results](#results)).
- **Statistics.** Simulator results come from one seeded run per trace, so differences under about 0.5 points are within what one seed can show. Throughput varied by 15 to 20% between runs.
- **Clients.** Tested with `redis-cli`, `redis-benchmark` and `nc`. Other client libraries may send startup commands this server does not implement.

---

## Repository structure

```
.
├── include/
│   ├── EvictionPolicy.h          # policy interface
│   ├── LRUPolicy.h
│   ├── ApproxLRUPolicy.h
│   ├── LFUPolicy.h
│   ├── ApproxLFUPolicy.h
│   ├── FrequencySketch.h         # doorkeeper + Count-Min Sketch + aging (TinyLFU)
│   ├── WTinyLFUPolicy.h
│   ├── RedisCommandHandler.h
│   ├── RedisDatabase.h
│   └── RedisServer.h
├── src/
│   ├── RedisCommandHandler.cpp
│   ├── RedisDatabase.cpp
│   ├── RedisServer.cpp
│   └── main.cpp                  # entry point: [port] [maxmemory] [policy]
├── tests/                        # unit tests per policy
├── tools/
│   ├── hit_ratio_bench.cpp       # first, small harness
│   ├── bench_full.cpp            # 1M-key simulator: hit | perf | sweep
│   ├── bench_server.sh           # redis-benchmark across all policies
│   └── plot_results.py           # CSV to PNG graphs
├── results/                      # CSVs, benchmark output and graphs shown above
├── Dockerfile
├── docker-compose.yml
├── .dockerignore
├── Makefile
├── test_all.sh                   # end-to-end command tests
├── Concepts,UseCases&Tests.md
└── README.md
```

---

## References

- James Smith, *Build Your Own Redis* (book)
- Einziger, Friedman and Manes, *TinyLFU: A Highly Efficient Cache Admission Policy*
- Redis documentation: eviction policies (approximate LRU and LFU)
