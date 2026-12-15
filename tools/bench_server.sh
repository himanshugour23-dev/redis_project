#!/bin/bash
# usage: ./tools/bench_server.sh   (run from project root, after a plain `make rebuild`)
BIN="$(pwd)/my_redis_server"
OUT="$(pwd)/server_bench.txt"
PORT=9100
MEM=20000000          # 20 MB: about 400k entries, fewer than the 1M-key keyspace, so eviction is active
RUNS=3
: > "$OUT"
for pol in lru approx-lru lfu approx-lfu wtinylfu; do
  d=$(mktemp -d); pushd "$d" >/dev/null
stdbuf -oL -eL "$BIN" $PORT $MEM $pol > server.log 2>&1 &
  pid=$!; sleep 2
  if ! grep -q "policy = $pol" server.log; then
    echo "!! $pol: server did not start with this policy:"; cat server.log
    kill $pid 2>/dev/null; popd >/dev/null; rm -rf "$d"; continue
  fi
  for r in $(seq 1 $RUNS); do
    redis-cli -p $PORT FLUSHALL >/dev/null
    echo "== $pol run $r" | tee -a "$OUT"
    redis-benchmark -p $PORT -c 50 -n 1000000 -r 1000000 -d 32 -t set,get -q 2>/dev/null \
      | tr '\r' '\n' | grep "requests per second" | tee -a "$OUT"
    if [ "$r" -eq 1 ]; then
      echo "keys resident: $(redis-cli -p $PORT KEYS '*' | wc -l)" | tee -a "$OUT"
    fi
  done
  kill $pid; wait $pid 2>/dev/null
  popd >/dev/null; rm -rf "$d"
done
echo "saved to $OUT"