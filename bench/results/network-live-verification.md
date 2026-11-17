# Network gateway and live-order verification

18 November 2026. All results below are newly measured; they are not illustrative estimates.

## Environment

Apple M2 MacBook Air, 8 GB host RAM, macOS 14.5. Ubuntu 24.04 Linux ARM64 in Docker Desktop, GCC 13.3.0, CMake 3.28.3, C++20 Release (`-O3 -DNDEBUG`), container quota 4 CPUs and 1,536 MiB. Host scheduling, VM/kernel overhead and the user's existing Docker services remain part of this environment. No CPU affinity, frequency control or bare-metal x86 measurement. Compiler/test runs finished before the recorded performance sweep. No performance run was discarded. Earlier concurrent native smoke timings are excluded from these final results.

## Gateway

Three fresh-process runs per setting, 1,000 warmup requests/client and 20,000 measured requests total/run; one outstanding request/client. Medians below are medians of the three run-level values, not a pooled p99. Request mix and measurement boundaries are detailed in the protocol/method guide.

| Clients | Achieved requests/s | RTT p50 us | RTT p95 us | RTT p99 us | p99 range across runs us | Admission-to-result p99 us |
|---:|---:|---:|---:|---:|---:|---:|
| 1 | 10,048 | 95.625 | 116.875 | 222.375 | 145.333-712.625 | 52.417 |
| 4 | 43,554 | 85.625 | 114.875 | 129.750 | 129.709-132.375 | 41.458 |

All **120,000 measured responses** were received and validated with zero benchmark failures; warmups are additional. RTT includes the client send through the complete server response. The server's separate admission timestamp is taken when a complete frame is extracted for queue admission, not at physical packet receipt. Its metric excludes earlier buffering and final response delivery. The one-client first run was materially slower and is retained in the raw data. Four clients change overlap/batching and scheduling; the results do not establish a universal latency improvement from adding clients. This closed-loop test is neither a saturation test nor evidence of production trading latency. Résumé figures round the four-client median to **43,600 requests/s and 130 microseconds p99 RTT**.

## Live-order workloads

**36 replays, 720,000 timed submissions, 181,890 cancellation requests, 181,890 successful cancellations.** All market orders filled and preload depth was restored after each cycle. Maximum resting population: 2 sides x 16 levels x 4,096 orders = **131,072 orders**. The 20%/80% setting is the share of cycles that cancel/replace; each cycle has two submissions. It is not an 80%-cancellation message mix. Seed 42 and per-configuration three-run medians:

| Depth/level | Levels/side | Cancel/replace cycles | Submissions/s | Limit p99 ns | Market p99 ns | Cancel p99 ns |
|---:|---:|---:|---:|---:|---:|---:|
| 16 | 1 | 20% | 24,548,700 | 84 | 125 | 125 |
| 16 | 1 | 80% | 23,411,200 | 125 | 125 | 125 |
| 16 | 16 | 20% | 17,862,500 | 167 | 125 | 167 |
| 16 | 16 | 80% | 16,651,600 | 167 | 125 | 125 |
| 256 | 1 | 20% | 23,466,100 | 125 | 125 | 125 |
| 256 | 1 | 80% | 21,131,400 | 125 | 125 | 125 |
| 256 | 16 | 20% | 20,196,900 | 125 | 125 | 167 |
| 256 | 16 | 80% | 15,493,900 | 166 | 167 | 167 |
| 4096 | 1 | 20% | 22,328,700 | 125 | 125 | 167 |
| 4096 | 1 | 80% | 18,641,500 | 125 | 125 | 167 |
| 4096 | 16 | 20% | 15,933,600 | 125 | 125 | 667 |
| 4096 | 16 | 80% | 9,593,670 | 125 | 167 | 459 |

The separate latency replay samples every eighth operation of each type, including clock overhead. Sub-microsecond values are quantised and sensitive to cache state/timer resolution. Preload and input generation are excluded; trade-history clearing is included in throughput. One-unit quantities and replenishment make this a different workload from the old random mixed benchmark. The rates must not be described as an optimisation gain relative to that benchmark.

## Verification

- Linux CMake Release/CTest: all four targets passed (core independent-reference regressions, bounded queue, 10 real-TCP gateway tests, live-workload smoke).
- All 10 gateway regressions and the live-workload smoke passed ASan/UBSan on Linux and macOS.
- Native queue FIFO/capacity/10,000-item producer-consumer/shutdown checks passed ThreadSanitizer. This is a queue check, not a claim that the whole gateway passed TSan.
- GitHub Actions was extended with gateway and live-workload sanitizer checks, but hosted CI has not been run or pushed.
- Disconnect replay is bounded in RAM. There is no durable restart recovery, authentication, TLS, market-data feed or failover.

## Reproduce

See `bench/network-order-entry.md` for CMake and direct compiler commands, protocol fields, workload generation, recovery boundaries and the benchmark runners. Full CSVs include every run. The Linux benchmark commands were:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 2
ctest --test-dir build --output-on-failure
python3 bench/run_gateway.py build --runs 3 --requests 20000 --output gateway.csv
python3 bench/run_live_workloads.py build --runs 3 --cycles 10000 --output live.csv
```
