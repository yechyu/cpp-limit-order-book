
#pragma once

#include "order_book.hpp"
#include "generator.hpp"

namespace lob {

struct BenchmarkResult {
    std::size_t orders{};
    double seconds{};
};

class Benchmark {
public:
    BenchmarkResult run(std::size_t nOrders, std::uint64_t seed);
};

}
