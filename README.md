# C++ Limit Order Book Simulator

A compact C++20 limit order book and matching-engine simulator. It models the core behaviour of an exchange-style order book: price-time priority, partial fills, market orders, cancellations, and a deterministic synthetic workload benchmark.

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
  types.hpp        Core aliases and enumerations
  order.hpp        Order, trade, and primitive domain types
  order_book.hpp   Matching-engine interface
  generator.hpp    Seeded synthetic order generator
  benchmark.hpp    Benchmark interface and result type
src/
  order_book.cpp   Matching and cancellation implementation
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

## Matching behaviour

The book keeps bids in descending price order and asks in ascending price order. An incoming buy order matches the lowest ask at or below its limit; an incoming sell order matches the highest bid at or above its limit. Trades execute at the resting order's price.

At a given price level, resting orders are held in a FIFO queue. This provides price-time priority: better prices always trade first, and earlier orders at the same price trade before later ones.

Market orders use the same matching loop but have no price limit. Any unfilled market-order quantity is discarded rather than added to the book.

## Benchmark workload

The built-in benchmark generates a reproducible stream of random **limit** orders using a fixed seed (`42`). Prices are centred around `10000`, quantities range from `1` to `100`, and sides are selected randomly. It measures the time spent submitting the generated orders to a fresh order book.

## License

No license has been selected yet. Add a license file before distributing or accepting external contributions.
