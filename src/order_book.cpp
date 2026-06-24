
#include "order_book.hpp"
#include <algorithm>

namespace lob {

void OrderBook::submit(const Order& order) {
    processLimit(order);
}

const std::vector<Trade>& OrderBook::recentTrades() const {
    return trades_;
}

void OrderBook::clearRecentTrades() {
    trades_.clear();
}

std::size_t OrderBook::restingOrderCount() const {
    std::size_t count{};

    for (const auto& [price, level] : bids_) {
        count += level.queue.size();
    }

    for (const auto& [price, level] : asks_) {
        count += level.queue.size();
    }

    return count;
}

void OrderBook::addResting(const OrderNode& node) {
    if (node.side == Side::Buy) {
        auto &level = bids_[node.price];
        level.queue.push_back(node);
        level.volume += node.quantity;
    } else {
        auto &level = asks_[node.price];
        level.queue.push_back(node);
        level.volume += node.quantity;
    }
}

}
