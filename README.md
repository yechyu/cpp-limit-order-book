# C++ Limit Order Book Simulator

A compact C++20 limit order book and matching-engine simulator. It models the core behaviour of an exchange-style order book: price-time priority, partial fills, market orders, cancellations, and a deterministic synthetic workload benchmark.

## Low-latency engine (flat price ladder)

`FastOrderBook` is the default engine for the simulator and the TCP gateway.
It replaces the `std::map`/`std::list` design (kept as `OrderBook`, the
baseline) with flat per-side price ladders, 64-bit occupancy bitmaps for
best-price search, intrusive FIFO lists in a pre-faulted node pool and an
open-addressing order-ID index. It performs **no heap allocation** on the
submit path after construction (checked by `hot_path_alloc_tests`).

Pinned five-run medians on x86-64 Linux (KVM, Xeon @ 2.1 GHz, GCC 13.3):

| Workload | Baseline | Flat ladder |
|---|---:|---:|
| 1M mixed submissions: throughput | 7.68 M/s | **13.99 M/s** |
| 1M mixed submissions: p99 / p99.9 | 423 / 1,520 ns | **241 / 431 ns** |
| 131,072 resting orders: throughput | 6.4 M/s | **18.3 M/s** |
| 131,072 resting orders: cancel p99 | 685 ns | **253 ns** |
| Instructions per submission (cachegrind) | 549 | **217** |

Both engines pass the same regressions and reference-matcher run, and a
600,000-operation book-vs-book check requires identical trades. Design,
trade-offs (price band, start-up memory) and full results:
[bench/results/flat-ladder-optimisation.md](bench/results/flat-ladder-optimisation.md).

```bash
./build/lob_simulator 1000000 mixed flat   # default engine
./build/lob_simulator 1000000 mixed list   # baseline
python3 bench/compare_engines.py build --runs 5 --cpu 1 --output engine-comparison.csv
```

## Features

- **Price-time priority** — orders match the best available price first, then FIFO within each price level.
- **Limit orders** — unfilled quantity rests on the book at its limit price.
- **Market orders** — consume available liquidity without resting on the book.
- **Partial fills** — both incoming and resting orders can be filled across multiple trades.
- **Order cancellation** — resting orders are located via an ID index and removed from their price level.
- **Deterministic workloads** — the seeded random-order generator makes benchmark inputs reproducible.
- **Throughput reporting** — the benchmark reports processed orders, elapsed time, and orders per second.

## Project layout

```text
include/
  fast_order_book.hpp  Flat-ladder, allocation-free matching engine
  types.hpp        Core aliases and enumerations
  order.hpp        Order, trade, and primitive domain types
  order_book.hpp   Matching-engine interface
  generator.hpp    Seeded synthetic order generator
  benchmark.hpp    Benchmark interface and result type
src/
  order_book.cpp   Baseline map/list matching and cancellation
  fast_order_book.cpp  Flat-ladder engine
  generator.cpp    Synthetic order generation
  benchmark.cpp    Timed benchmark workload
  main.cpp         Command-line entry point
```

## Requirements

- A compiler with C++20 support (for example, Clang 10+, GCC 10+, or MSVC 19.28+)
- CMake 3.16 or later

## Build

### With CMake

```bash
cmake -S . -B build
cmake --build build -j
```

The executable is written to `build/lob_simulator` on macOS and Linux (or `build/lob_simulator.exe` on Windows).

### Without CMake

If you already have a C++20 compiler, build every source file directly from the repository root:

```bash
g++ -std=c++20 -O3 -Iinclude src/*.cpp -o lob_simulator
```

This writes the executable to `./lob_simulator` (`./lob_simulator.exe` on Windows when using a compatible compiler).

## Run the benchmark

Run with the default workload of one million orders:

```bash
./build/lob_simulator
```

For a direct build, use:

```bash
./lob_simulator
```

Or provide the number of synthetic orders to process:

```bash
./build/lob_simulator 1000000
```

For a direct build, use:

```bash
./lob_simulator 1000000
```

Example output:

```text
Orders: 1000000
Time: 0.42 s
Throughput: 2380952 orders/sec
```

Timing and throughput naturally vary by machine and build configuration. For representative results, use a release/optimised build.

## Correctness checks

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

Without CMake, compile and run the same test executable:

```bash
c++ -std=c++20 -O3 -DNDEBUG -Iinclude tests/order_book_tests.cpp src/order_book.cpp src/fast_order_book.cpp -o order_book_tests
./order_book_tests
```

The checks cover bid and ask price/FIFO priority, resting-price execution,
partial fills, cancellation after a partial fill, repeat and unknown cancels,
price bounds, and whether unfilled quantity rests.

## Matching behaviour

The book keeps bids in descending price order and asks in ascending price order. An incoming buy order matches the lowest ask at or below its limit; an incoming sell order matches the highest bid at or above its limit. Trades execute at the resting order's price.

At a given price level, resting orders are held in a FIFO queue. This provides price-time priority: better prices always trade first, and earlier orders at the same price trade before later ones.

Market orders use the same matching loop but have no price limit. Any unfilled market-order quantity is discarded rather than added to the book.

## Benchmark workload

Limit-only mode generates limit orders with seed 42. Prices are centred around
10,000, quantities range from 1 to 100, and sides are random. Generation takes
place before timing order submission to a fresh book.

```bash
./build/lob_simulator 1000000 limit
./build/lob_simulator 1000000 mixed
```

Mixed mode uses approximately 70% limits, 10% markets, and 20% cancellation
requests. A cancellation chooses from the most recent 256 limit order IDs, so
some targets have already traded or been cancelled. The result reports both the
number of attempts and the number that found and cancelled a resting order.

Throughput is timed in one uninstrumented replay. A second replay into a fresh
book samples submission latency and counts successful cancels. The p50 and p99
are nearest-rank percentiles across up to 100,000 evenly spaced operations, and
include clock-read overhead. These are in-process submission timings for the
whole mix, with no network or market-data feed in the measured path.

### Previous deque implementation: reproduced mixed result

MacBook Air, Apple M2 (arm64), 8 GB, macOS 14.5, Apple Clang 15.0.0:

```bash
c++ -std=c++20 -O3 -DNDEBUG -Iinclude src/*.cpp -o lob_simulator
for run in 1 2 3 4 5; do ./lob_simulator 1000000 mixed; done
```

The median across five runs was **4.53 million submissions/s**, with
**167 ns p50** and **1,875 ns p99** from the sampled replays. Each run had
700,012 limits, 100,062 markets and 199,926 cancel requests. Of the cancel
requests, 37,917 removed a resting order. Results vary by machine and build.

## License

No license has been selected yet. Add a license file before distributing or accepting external contributions.

## Direct cancellation and reference testing

The current implementation uses FIFO `std::list` queues and stable iterators in
the order-ID index, replacing linear queue scans and deferred tombstone cleanup.
Copying rebuilds the index, moving preserves node handles, and fills update
price-level volume. An independent matcher checks 100,000 generated commands;
release and ASan/UBSan regression runs passed locally.

[Before/after timings, correctness and trade-offs](bench/results/cancellation-optimisation.md)
show the deep-cancellation improvement and the limit-only throughput regression.
The older results below describe the former deque implementation.

The GitHub Actions workflow configures release/CTest and sanitizer checks on
Linux and macOS; it has not run remotely until these changes are pushed.

## Cancellation depth profiling

`cancel_depth_bench` times successful cancellation at the front, middle and
tail of known-depth queues, then measures the first match after a cancelled
prefix. [Commands, methodology and results](bench/results/cancellation-depth.md)
include five runs and the raw per-run data.

## Networked order entry and live workloads

The POSIX TCP gateway separates nonblocking socket I/O from a single matching
worker through bounded queues. It adds per-session request sequencing, duplicate
response replay and bounded in-process reconnect recovery. Live-order workloads
exercise successful cancels, market fills and replenishment at controlled depths.

[Protocol, build commands, recovery limits and benchmark methods](bench/network-order-entry.md)
include direct compiler commands for macOS/Linux. The original in-process
simulator remains independent of the gateway.
