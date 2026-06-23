
#pragma once
#include "types.hpp"

namespace lob {

struct Order {
    OrderId id{};
    OrderType type{OrderType::Limit};
    Side side{Side::Buy};
    Price price{};
    Quantity quantity{};
    Timestamp timestamp{};
};

struct Trade {
    OrderId aggressor{};
    OrderId resting{};
    Price price{};
    Quantity quantity{};
    Timestamp timestamp{};
};

}
