
#include "benchmark.hpp"
#include <chrono>

namespace lob {

BenchmarkResult Benchmark::run(std::size_t nOrders, std::uint64_t seed) {

    RandomOrderGenerator gen(seed);
    auto orders = gen.generate(nOrders);

    OrderBook book;

    auto start = std::chrono::steady_clock::now();

    for (auto &o : orders) {
        book.submit(o);
    }
    auto end = std::chrono::steady_clock::now();

    double seconds = std::chrono::duration<double>(end - start).count();

    BenchmarkResult r;
    r.orders = nOrders;
    r.seconds = seconds;
    r.throughput = seconds > 0.0 ? static_cast<double>(nOrders) / seconds : 0.0;

    return r;
}

}
