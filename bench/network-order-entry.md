# Networked order entry and live-order workloads

This is a bounded, educational TCP front end to the existing matcher, not an exchange protocol or a production trading service. It binds **127.0.0.1 only**. Session names are namespaces, not authentication. No TLS, durable journal, restart recovery, passive fill feed or failover is implemented.

## Design

A nonblocking `poll` thread handles socket reads/writes. A single matching worker exclusively owns the book, sessions and live-order metadata. Two bounded mutex/condition-variable queues separate I/O and matching; they are intentionally not lock-free. Full request queues suspend socket reads. Buffers, frames, output, connections, sessions, live orders and replay history have explicit caps. An output-cap violation disconnects the slow reader; it can recover within the replay window. Disconnecting does **not** cancel resting orders. Partial frames are buffered and TCP half-close drains complete queued commands and responses.

Admission to the worker's FIFO determines processing order across connections; TCP arrival times across clients do not establish a universal order. Responses have a monotonically increasing global execution sequence, including sequenced business rejections. The existing engine still provides price/time matching priority.

## Build and check (macOS / Linux)

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 2
ctest --test-dir build --output-on-failure
./build/order_gateway 9000
```

Without CMake, from the repository root:

```bash
mkdir -p build
c++ -std=c++20 -O3 -DNDEBUG -pthread -Iinclude net/main.cpp net/gateway.cpp net/session_engine.cpp src/order_book.cpp src/fast_order_book.cpp -o build/order_gateway
c++ -std=c++20 -O3 -DNDEBUG -pthread bench/order_entry_bench.cpp -o build/order_entry_bench
c++ -std=c++20 -O3 -DNDEBUG -Iinclude bench/live_workload.cpp src/order_book.cpp src/fast_order_book.cpp -o build/live_workload_bench
c++ -std=c++20 -O3 -DNDEBUG -pthread -Iinclude tests/bounded_queue_tests.cpp -o build/bounded_queue_tests
./build/bounded_queue_tests
python3 tests/network_gateway_tests.py build/order_gateway
./build/live_workload_bench 1000 80 4 2
```

The network tests cover duplicate retry/conflict/gap handling, reconnect replay and expiry, session isolation, reused client order IDs, fragmented frames, half-close, capacity bounds and four concurrent clients. Queue tests cover FIFO/capacity, a 10,000-item producer/consumer exchange and close waking blocked producers. Existing independent-reference matcher tests remain separate.

## Wire protocol

ASCII, newline-terminated, at most 256 bytes per frame (excluding newline):

```text
HELLO <session> <last-received-sequence>
WELCOME <session> <next-sequence> <oldest-replay-sequence>
REQ <sequence> L <client-order-id> B|S <positive-integer-price> <positive-quantity>
REQ <sequence> M <client-order-id> B|S <positive-quantity>
REQ <sequence> C <client-order-id>
REQ <sequence> Q <client-order-id>
R <sequence> <execution-sequence> <code> <client-order-id> <filled> <remaining> <trade-count> <admission-to-result-ns>
```

Start a new session with acknowledgement 0. Sequences start at 1; one active connection is allowed per session. Client order IDs are scoped to the session and cannot be reused while live. Matching uses separate globally assigned engine order IDs. A query reports current open quantity; a market order's unfilled remainder is discarded.

For an in-window retry, identical request bytes replay the **original response** without executing again. Different bytes at the same sequence produce `SEQUENCE_CONFLICT`; gaps return the expected sequence. Business rejections consume a sequence and are cached. An invalid frame/sequence envelope does not consume one. Cached latency describes the original execution, not the retry.

On reconnect, `HELLO session last-received` returns missed responses after `WELCOME`. An acknowledgement ahead of the server is rejected. An acknowledgement older than the bounded cache returns `RECOVERY_WINDOW_EXPIRED`; a direct expired retry returns `REPLAY_EXPIRED`. These cases require explicit client reconciliation, not blind resubmission. Sessions are not automatically evicted and can exhaust their configured capacity. State and cached responses are lost on server restart; this is **in-process disconnect recovery only**, not durable exactly-once execution.

Defaults: queues 256 each, replay 64 responses/session, 64 sessions, 16,384 live orders, 64 clients, 64 KiB output/client, 8 KiB input/client. CLI overrides are `--queue`, `--replay`, `--sessions`, `--orders`, `--clients`, `--out-bytes`; invalid/unbounded values are rejected. Limit prices outside the flat engine's ladder (above 65,535) are rejected with `PRICE_BAND` and consume a sequence. A full live-order cap conservatively rejects new limit orders even if they might cross; markets/cancels remain available.

## Measurements

```bash
python3 bench/run_gateway.py build --runs 3 --requests 20000 --output gateway.csv
python3 bench/run_live_workloads.py build --runs 3 --cycles 10000 --output live.csv
```

Gateway: a fresh process per run, 1,000 warmup requests/client, then 20,000 measured requests total, with either one or four clients and one outstanding request/client. The repeating mix is 25% limit, 25% market, 25% cancel, 25% query; clients may trade against one another, so cancels may miss. Client RTT runs from just before send through the complete execution response. It includes framing, kernel transport, scheduling, queueing and response formatting/delivery. The separate server metric starts when the I/O thread extracts a complete frame for admission and ends after matching, before response formatting. It excludes earlier socket/input-buffer waiting and final delivery; it must not be called full receipt-to-response latency. Both include measurement overhead. Throughput is closed-loop achieved throughput, not a saturation/capacity result; tail latency is subject to coordinated omission.

Live-order sweep: preload both sides, then generate a deterministic seed-42 stream outside timing. Each cycle is either a cancel of a known live order plus a replacement, or a one-unit market fill plus replacement of the removed order. Depth stays constant. Sweep 16/256/4,096 orders per level, 1/16 levels per side, and 20%/80% **cancel/replace cycles**. Since each cycle has two submissions, these percentages are not cancellation shares of all submissions. All cancels must hit and all markets must fill. Three runs per configuration, 10,000 cycles (20,000 submissions) each. Throughput and sampled per-operation latency use separate replays; latency samples every eighth operation of each type and includes clock overhead. Trade-history clearing is included in throughput. Generation, preload and validation outside submission calls are excluded. This is a steady-depth synthetic test, not a live-market trace or a soak test. One-unit quantities and replenishment are deliberately simpler than the original mixed benchmark; throughput is not comparable as an optimisation gain.

[Recorded Linux results and raw data](results/network-live-verification.md) describe the machine, limits, variability and all configurations.
