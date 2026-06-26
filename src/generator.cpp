
#include "generator.hpp"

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

}
