# Historical baseline: successful cancellation and cancelled-prefix cost

This is the former deque implementation. See [current comparison](cancellation-optimisation.md).

Measured 18 November 2026 on a MacBook Air, Apple M2 (arm64), 8 GB,
macOS 14.5, Apple Clang 15.0.0. Results are specific to this host and workload.

## Reproduce

From the repository root:

```sh
mkdir -p build
c++ -std=c++20 -O3 -DNDEBUG -Iinclude bench/cancel_depth.cpp src/order_book.cpp -o build/cancel_depth_bench
for run in 1 2 3 4 5; do
  ./build/cancel_depth_bench 2000 > "build/cancel-depth-$run.csv"
done
```

CMake also builds the `cancel_depth_bench` target.

## Method

Every measured operation uses a fresh book preloaded with 16, 256 or 4,096
one-unit bids at one price. Fixture construction, destruction, cancellation
setup and correctness checks are excluded from the timed interval.

- `cancel_live` cancels an existing live order at the front, middle or tail.
  Every sample checks that the resting count fell by one and no trade occurred.
- `match_after_cancelled_prefix` cancels all but the final bid before timing
  one incoming market sell. The timing includes skipping the cancelled prefix,
  matching the live tail order, recording the fill and removing the level.
  Every sample checks the exact remaining order ID and executed quantity.
- Each case has 50 warmup samples and 2,000 timed samples per run. The table
  reports medians of the five per-run nearest-rank p50/p99 values.
- The intervals include the cost of reading the clock. A just-built queue is
  relatively cache-warm. These are in-process microbenchmarks on macOS.
- The matching and cancellation implementation is unchanged by this benchmark.

## Results

| Operation | Initial queue depth | Position | Median p50 (ns) | Median p99 (ns) |
|---|---|---|---:|---:|
| cancel_live | 16 | front | 42 | 84 |
| cancel_live | 16 | middle | 83 | 84 |
| cancel_live | 16 | tail | 83 | 84 |
| match_after_cancelled_prefix | 16 | tail | 209 | 250 |
| cancel_live | 256 | front | 42 | 84 |
| cancel_live | 256 | middle | 208 | 209 |
| cancel_live | 256 | tail | 292 | 334 |
| match_after_cancelled_prefix | 256 | tail | 1,292 | 1,375 |
| cancel_live | 4096 | front | 42 | 125 |
| cancel_live | 4096 | middle | 2,083 | 2,250 |
| cancel_live | 4096 | tail | 4,125 | 4,250 |
| match_after_cancelled_prefix | 4096 | tail | 18,958 | 27,333 |

The tail-cancel p99 rises from 84 ns at depth 16 to 4,250 ns at depth 4,096.
The cancelled-prefix p99 at depth 4,096 is 27,333 ns. The ID hash index locates a
price level, while cancelling an order scans that level's deque. Removing
tombstones at the next match creates a separate cost.

Raw measurements are in `cancel-depth.csv`.
