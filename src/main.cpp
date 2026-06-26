
#include "benchmark.hpp"
#include <string>
#include <iostream>

using namespace lob;

int main(int argc, char** argv) {

    std::size_t orders = 1000000;

    if (argc > 1) {
        orders = std::stoull(argv[1]);
    }
    Benchmark bench;
    auto result = bench.run(orders, 42);

    std::cout << "Orders: " << result.orders << "\n";
    std::cout << "Time: " << result.seconds << " s\n";
    std::cout << "Throughput: " << result.throughput << " orders/sec\n";

}
