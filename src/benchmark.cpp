#include "benchmark.hpp"
#include <algorithm>
#include <chrono>

namespace lob {
namespace {

using Clock = std::chrono::steady_clock;

// Nearest-rank percentile, with the percentile expressed in tenths (999 = p99.9).
double nearestRank(const std::vector<double>& sortedSamples, std::size_t permille) {
    const auto rank = std::max<std::size_t>(1, (sortedSamples.size() * permille + 999) / 1000);
    return sortedSamples[rank - 1];
}

template <class Book>
void measureMixedWorkload(const std::vector<Order>& orders, BenchmarkResult& result) {
    constexpr std::size_t maxSamples = 100000;
    const std::size_t stride = orders.empty() ? 1 : 1 + (orders.size() - 1) / maxSamples;
    std::vector<double> samples;
    samples.reserve(std::min(orders.size(), maxSamples));

    Book book;
    for (std::size_t i = 0; i < orders.size(); ++i) {
        const Order& order = orders[i];
        const bool isCancel = order.type == OrderType::Cancel;
        const auto before = isCancel ? book.restingOrderCount() : 0;

        if (i % stride == 0) {
            const auto start = Clock::now();
            book.submit(order);
            samples.push_back(std::chrono::duration<double, std::nano>(Clock::now() - start).count());
        } else {
            book.submit(order);
        }

        switch (order.type) {
            case OrderType::Limit: ++result.limitOrders; break;
            case OrderType::Market: ++result.marketOrders; break;
            case OrderType::Cancel:
                ++result.cancelRequests;
                if (book.restingOrderCount() < before) ++result.successfulCancels;
                break;
        }
    }

    if (!samples.empty()) {
        std::sort(samples.begin(), samples.end());
        result.latencySamples = samples.size();
        result.p50Nanoseconds = nearestRank(samples, 500);
        result.p99Nanoseconds = nearestRank(samples, 990);
        result.p999Nanoseconds = nearestRank(samples, 999);
    }
}

template <class Book>
BenchmarkResult runWith(const std::vector<Order>& orders, Workload workload) {
    BenchmarkResult result;
    result.orders = orders.size();
    {
        Book book;

        const auto start = Clock::now();
        for (const auto& order : orders) {
            book.submit(order);
        }
        result.seconds = std::chrono::duration<double>(Clock::now() - start).count();
    }

    if (result.seconds > 0.0) {
        result.throughput = static_cast<double>(result.orders) / result.seconds;
    }

    if (workload == Workload::Mixed) {
        // Replay into a fresh book so per-operation timing and cancel counters
        // do not affect the throughput measurement.
        measureMixedWorkload<Book>(orders, result);
    }
    return result;
}

}  // namespace

BenchmarkResult Benchmark::run(std::size_t nOrders, std::uint64_t seed, Workload workload, Engine engine) {
    RandomOrderGenerator generator(seed);
    const auto orders = workload == Workload::Mixed ? generator.generateMixed(nOrders) : generator.generate(nOrders);
    return engine == Engine::List ? runWith<OrderBook>(orders, workload) : runWith<FastOrderBook>(orders, workload);
}

}
