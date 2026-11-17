# Cancellation implementation comparison

Measured 18 November 2026: MacBook Air, Apple M2 (arm64), 8 GB, macOS 14.5,
Apple Clang 15.0.0, C++20, -O3 -DNDEBUG. Both variants used identical benchmark
source and flags. Runs alternated before/after order, five runs per variant.

The baseline engine is from commit fd032cb79da9270e3d77ddacdf465279dbf04e89.
It scans a deque to cancel, leaving a zero-quantity tombstone. The new engine
stores stable list iterators and a price-level pointer in the ID index, removes
cancelled nodes immediately, and erases empty price levels. Queue removal is
O(1) after expected-O(1) hash lookup; deleting an empty map level is O(log P).
This is a single-threaded simulator, not a live exchange or network benchmark.

## Cancellation and next-match latency

Each sample starts with a fresh book of known-depth one-unit bids at one price.
Only submit() is timed. Setup, destruction and assertions are excluded. Each
case has 50 warmups followed by 2,000 samples. The table gives the median of
five per-run nearest-rank p99 values. Clock overhead is included; fixtures are
cache-warm and neither CPU frequency nor affinity is pinned. No sanitizer was
used for timing. Sub-microsecond results are affected by clock resolution.

| Operation | Initial depth | Position | Baseline p99 (ns) | New p99 (ns) |
|---|---:|---|---:|---:|
| cancel_live | 16 | front | 84 | 125 |
| cancel_live | 16 | middle | 84 | 125 |
| cancel_live | 16 | tail | 84 | 125 |
| match_after_cancelled_prefix | 16 | tail | 250 | 250 |
| cancel_live | 256 | front | 84 | 125 |
| cancel_live | 256 | middle | 209 | 125 |
| cancel_live | 256 | tail | 334 | 125 |
| match_after_cancelled_prefix | 256 | tail | 1,375 | 375 |
| cancel_live | 4096 | front | 84 | 125 |
| cancel_live | 4096 | middle | 2,209 | 167 |
| cancel_live | 4096 | tail | 4,291 | 209 |
| match_after_cancelled_prefix | 4096 | tail | 25,042 | 459 |

At depth 4,096, tail-cancel p99 fell from 4,291 to 209 ns (95.1% lower).
The cancelled-prefix case cancels the first depth-minus-one orders before
timing one market sell. The new structure has already removed those entries;
the old structure must skip them while matching. The interval still includes
recording the fill and removing the final level. Every sample checks the
remaining count, trade count, order ID and quantity outside timing.

## Throughput and trade-off

Seed 42, one million generated submissions, five runs per workload and variant.
Generation is outside timing. Throughput uses an uninstrumented replay; latency
sampling is done in a separate replay. Mixed mode has 700,012 limits, 100,062
markets and 199,926 cancel attempts, of which 37,917 succeed. It is distinct from
the targeted benchmark where every cancellation hits a known live order.

| Workload | Baseline submissions/s | New submissions/s | Change |
|---|---:|---:|---:|
| limit | 4,797,140 | 4,344,610 | -9.4% |
| mixed | 4,543,690 | 5,206,000 | +14.6% |

The list/index design improves the cancellation-heavy paths and this mixed
workload, but regresses limit-only throughput. It adds per-node allocation and
pointer/iterator storage. Allocation counts, memory use and cache misses were
not measured, so they are design considerations, not quantified explanations.
No Linux performance result is claimed. The Linux/macOS CI configuration has
been added locally but has not run on hosted runners.

## Correctness

Release and AddressSanitizer/UndefinedBehaviorSanitizer builds passed the suite.
An independent scan-based reference matcher checks 100,000 generated operations
(10 seeds, 10,000 commands each), comparing every trade and resting count, then
drains both sides. Deterministic regressions cover price/FIFO priority, partial
fills, front/middle/tail cancellation on both sides, level deletion and reuse,
unknown/repeated cancels, and independent copy/move indexes. Level volume is
also updated as fills occur. The public submit/trades/count API is preserved.
Inputs assume unique live order IDs and positive quantities.

## Reproduce without CMake

```sh
mkdir -p build/baseline/include build/baseline/src
baseline=fd032cb79da9270e3d77ddacdf465279dbf04e89
git show "$baseline:include/order_book.hpp" > build/baseline/include/order_book.hpp
git show "$baseline:src/order_book.cpp" > build/baseline/src/order_book.cpp
cp include/order.hpp include/types.hpp build/baseline/include/
c++ -std=c++20 -O3 -DNDEBUG -Ibuild/baseline/include bench/cancel_depth.cpp build/baseline/src/order_book.cpp -o build/cancel_before
c++ -std=c++20 -O3 -DNDEBUG -Iinclude bench/cancel_depth.cpp src/order_book.cpp -o build/cancel_after
for run in 1 2 3 4 5; do
  ./build/cancel_before 2000 > "build/before-$run.csv"
  ./build/cancel_after 2000 > "build/after-$run.csv"
done
c++ -std=c++20 -O3 -DNDEBUG -Iinclude src/*.cpp -o build/lob_simulator
./build/lob_simulator 1000000 mixed
c++ -std=c++20 -O3 -DNDEBUG -Iinclude tests/order_book_tests.cpp src/order_book.cpp -o build/order_book_tests
./build/order_book_tests
```

Raw before/after cancellation measurements: `cancellation-comparison.csv`.
Per-run throughput output: `throughput-comparison.csv`.
Earlier pre-optimisation profiling remains in `cancellation-depth.md` and
`cancel-depth.csv`; those tables describe the former implementation.
