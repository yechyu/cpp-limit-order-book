
#pragma once

#include "order.hpp"
#include <random>
#include <vector>

namespace lob {

class RandomOrderGenerator {
public:
    explicit RandomOrderGenerator(std::uint64_t seed);

    std::vector<Order> generate(std::size_t n);
    std::vector<Order> generateMixed(std::size_t n);

private:
    Order next();

    std::mt19937_64 rng_;
    std::uniform_int_distribution<int> sideDist_{0,1};
    std::uniform_int_distribution<int> qtyDist_{1,100};
    std::uniform_int_distribution<int> priceOffset_{-50,50};

    OrderId nextId_{1};
    Timestamp ts_{0};
};

}
