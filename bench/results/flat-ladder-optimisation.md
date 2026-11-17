# Flat price ladder vs `std::map`/`std::list` baseline

Measured 18 November 2026 on x86-64 Linux: KVM guest, 2 vCPUs of an Intel Xeon
@ 2.10 GHz, GCC 13.3, `-O3 -DNDEBUG` (CMake Release). Every benchmark process
was pinned to CPU 1 with `taskset`. This is a shared virtual machine, not bare
metal: there is no frequency pinning, isolated core or huge-page setup, so
treat absolute numbers as indicative and the flat/list ratios as the result.
Full environment: [`x86-environment.txt`](x86-environment.txt).

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j
ctest --test-dir build --output-on-failure
python3 bench/compare_engines.py build --runs 5 --cpu 1 --output bench/results/engine-comparison.csv
```

Five runs per engine, alternating which engine goes first. Tables give medians
of the five runs; raw rows are in [`engine-comparison.csv`](engine-comparison.csv)
and the medians in [`engine-comparison-summary.csv`](engine-comparison-summary.csv).
Latency percentiles are nearest-rank, include `steady_clock` read overhead
(roughly 20 ns here), and sub-100 ns values are near clock resolution.

## What changed

| | `OrderBook` (baseline, kept) | `FastOrderBook` (new) |
|---|---|---|
| Price levels | `std::map<Price, Level>` per side (red-black tree) | Flat array per side indexed by `price - minPrice` |
| Best price after a level empties | Tree `begin()` after erase | Next set bit in a 64-bit occupancy bitmap (`countr_zero` / `countl_zero`) |
| FIFO per level | `std::list<OrderNode>` (one heap node per order) | Intrusive doubly linked list of 32-bit indices into a pre-allocated node pool |
| Cancel-by-ID index | `std::unordered_map<OrderId, iterator>` | Open-addressing hash table (Fibonacci hashing, linear probing, backward-shift deletion, load ≤ 0.5) |
| Hot-path heap allocation | Every resting order, index entry and new level | None after construction (verified by `hot_path_alloc_tests`) |
| Copy | Rebuilds the iterator index | Member-wise (all state is index-based) |

Trade-offs: limit prices must lie inside a configured band (default 0–65,535;
the gateway rejects others with `PRICE_BAND`), and a default-constructed book
pre-faults about 6 MB (two 1 MB ladders, a 2 MB pool, a 2 MB index). Capacities
are configurable; exceeding one doubles that buffer once instead of failing.

## Correctness

* `order_book_tests` runs every deterministic regression and the 100,000-operation
  independent reference matcher against **both** engines, plus a third pass with
  tiny initial capacities to force pool, index and trade-buffer growth.
* A book-vs-book check replays 600,000 random operations into both engines and
  requires identical trades (aggressor, resting ID, price, quantity, timestamp)
  and resting counts after every operation. Price bands cover dense, sparse
  (0–4,095, scans across empty bitmap words) and narrow cases, with forced hits
  on band edges and on bitmap word boundaries.
* `hot_path_alloc_tests` replaces global `operator new` and counts allocations
  over 1,000,000 mixed submissions: **0** for the flat engine, **1,248,855** for
  the baseline.
* The order book tests, the gateway's TCP tests and the live-order workload pass
  under ASan/UBSan.

## Results

### Mixed workload (`lob_simulator 1000000 mixed`, ~70% limit / 10% market / 20% cancel)

| Metric | Baseline | Flat ladder | Change |
|---|---:|---:|---:|
| Throughput (submissions/s) | 7.68 M | **13.99 M** | 1.82× |
| p50 submit latency | 114 ns | 80 ns | −30% |
| p99 submit latency | 423 ns | 241 ns | −43% |
| p99.9 submit latency | 1,520 ns | **431 ns** | −72% |

Limit-only throughput: 6.20 M → 11.68 M submissions/s (1.89×).

### Live-order workload (200,000 cancel/replace and market/replenish cycles, every cancel hits a live order)

| Resting orders | Metric | Baseline | Flat ladder | Change |
|---|---|---:|---:|---:|
| 8,192 (16 levels × 256) | Throughput | 18.2 M/s | 39.8 M/s | 2.19× |
| | Cancel p99 | 177 ns | 138 ns | −22% |
| 131,072 (1,024 levels × 64) | Throughput | 6.4 M/s | **18.3 M/s** | 2.85× |
| | Cancel p99 | 685 ns | 253 ns | −63% |
| | Limit p99 | 427 ns | 222 ns | −48% |

The gap widens with book size because the baseline's tree, list nodes and hash
nodes are scattered across the heap, while the flat engine's state is a few
contiguous arrays.

### Cancellation depth (`cancel_depth_bench 2000`, fresh book per sample)

| Queue depth | Position | Baseline p99 | Flat p99 |
|---:|---|---:|---:|
| 16 | tail | 59 ns | 42 ns |
| 256 | tail | 144 ns | 59 ns |
| 4,096 | tail | 310 ns | 76 ns |
| 4,096 | first match after cancelled prefix | 382 ns | 88 ns |

Because this benchmark builds a new book for every sample, the flat engine is
sized to the fixture (one price band of 128 ticks, capacity = depth). With the
6 MB defaults its first touches are cache-cold and it was **slower** than the
baseline at depths 16 and 256 (p99 ~200–250 ns); a long-lived engine pays that
cost once at start-up.

### Cache profile (cachegrind, 1,000,000 mixed submissions)

`valgrind --tool=cachegrind --cache-sim=yes --branch-sim=yes build/cache_profile 1000000 flat|list|none`.
`none` only generates the orders, so engine cost = engine run − `none` run.
Raw summaries: [`cachegrind/`](cachegrind/).

| Per submission | Baseline | Flat ladder | Change |
|---|---:|---:|---:|
| Instructions | 549 | 217 | −60% |
| Data references | 252 | 99 | −61% |
| L1 data misses | 2.90 | 1.54 | −47% |
| Branch mispredicts | 5.47 | 2.99 | −45% |

`perf` is not available in this VM, so hardware counters were not collected.
