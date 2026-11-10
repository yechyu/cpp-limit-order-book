#include "benchmark.hpp"
#include <charconv>
#include <iostream>
#include <string_view>

int main(int argc, char** argv) {
    const auto usage = [&] {
        std::cerr << "Usage: " << argv[0] << " [positive order count] [limit|mixed] [flat|list]\n";
        return 1;
    };

    if (argc > 4) return usage();

    std::size_t orders = 1000000;
    if (argc >= 2) {
        const std::string_view value = argv[1];
        const auto end = value.data() + value.size();
        const auto parsed = std::from_chars(value.data(), end, orders);
        if (parsed.ec != std::errc{} || parsed.ptr != end || orders == 0) return usage();
    }

    auto workload = lob::Workload::LimitOnly;
    if (argc >= 3) {
        const std::string_view value = argv[2];
        if (value == "mixed") {
            workload = lob::Workload::Mixed;
        } else if (value != "limit") {
            return usage();
        }
    }

    auto engine = lob::Engine::Flat;
    if (argc == 4) {
        const std::string_view value = argv[3];
        if (value == "list") {
            engine = lob::Engine::List;
        } else if (value != "flat") {
            return usage();
        }
    }

    constexpr std::uint64_t seed = 42;
    lob::Benchmark benchmark;
    const auto result = benchmark.run(orders, seed, workload, engine);

    std::cout << "Engine: " << (engine == lob::Engine::Flat ? "flat" : "list") << '\n'
              << "Orders: " << result.orders << '\n'
              << "Time: " << result.seconds << " s\n"
              << "Throughput: " << result.throughput << " orders/sec\n";

    if (workload == lob::Workload::Mixed) {
        std::cout << "Limit orders: " << result.limitOrders << '\n'
                  << "Market orders: " << result.marketOrders << '\n'
                  << "Cancel requests: " << result.cancelRequests << '\n'
                  << "Successful cancels: " << result.successfulCancels << '\n'
                  << "Latency samples: " << result.latencySamples << '\n'
                  << "P50 submit latency: " << result.p50Nanoseconds << " ns\n"
                  << "P99 submit latency: " << result.p99Nanoseconds << " ns\n"
                  << "P99.9 submit latency: " << result.p999Nanoseconds << " ns\n";
    }
}
