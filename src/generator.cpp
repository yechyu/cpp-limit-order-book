
#include "generator.hpp"
#include <algorithm>
#include <array>

namespace lob {

RandomOrderGenerator::RandomOrderGenerator(std::uint64_t seed)
: rng_(seed) {}

Order RandomOrderGenerator::next() {

    Side side = sideDist_(rng_) ? Side::Buy : Side::Sell;

    Order o;
    o.id = nextId_++;
    o.type = OrderType::Limit;
    o.side = side;
    o.price = 10000 + priceOffset_(rng_);
    o.quantity = qtyDist_(rng_);
    o.timestamp = ++ts_;

    return o;
}

std::vector<Order> RandomOrderGenerator::generate(std::size_t n) {

    std::vector<Order> out;
    out.reserve(n);

    for (std::size_t i = 0; i < n; ++i) {
        out.push_back(next());
    }
    return out;
}

std::vector<Order> RandomOrderGenerator::generateMixed(std::size_t n) {
    std::vector<Order> orders;
    orders.reserve(n);

    // Keep recent limit IDs as cancel candidates. Some have already traded or
    // been cancelled, as they would in a stream racing against executions.
    std::array<OrderId, 256> recentLimits{};
    std::size_t limits = 0;
    std::uniform_int_distribution<int> operation(0, 99);

    for (std::size_t i = 0; i < n; ++i) {
        Order order = next();
        const int choice = operation(rng_);
        if (choice < 10) {
            order.type = OrderType::Market;
            order.price = 0;
        } else if (choice < 30 && limits > 0) {
            const auto last = std::min(limits, recentLimits.size()) - 1;
            std::uniform_int_distribution<std::size_t> target(0, last);
            order.type = OrderType::Cancel;
            order.cancelTarget = recentLimits[target(rng_)];
        } else {
            recentLimits[limits % recentLimits.size()] = order.id;
            ++limits;
        }
        orders.push_back(order);
    }
    return orders;
}

}
