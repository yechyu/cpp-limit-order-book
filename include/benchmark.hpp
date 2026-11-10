
#pragma once

#include "order_book.hpp"
#include "fast_order_book.hpp"
#include "generator.hpp"

namespace lob {

enum class Workload { LimitOnly, Mixed };
enum class Engine { List, Flat };

struct BenchmarkResult {
    std::size_t orders{};
    double seconds{};
    double throughput{};
    std::size_t limitOrders{};
    std::size_t marketOrders{};
    std::size_t cancelRequests{};
    std::size_t successfulCancels{};
    std::size_t latencySamples{};
    double p50Nanoseconds{};
    double p99Nanoseconds{};
    double p999Nanoseconds{};
};

class Benchmark {
public:
    BenchmarkResult run(std::size_t nOrders, std::uint64_t seed, Workload workload = Workload::LimitOnly,
                        Engine engine = Engine::Flat);
};

}
