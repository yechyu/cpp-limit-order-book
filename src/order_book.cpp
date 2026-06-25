
#include "order_book.hpp"
#include <algorithm>

namespace lob {

void OrderBook::submit(const Order& order) {
    switch(order.type) {
        case OrderType::Limit: processLimit(order); break;
        case OrderType::Market: processMarket(order); break;
    }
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

void OrderBook::processLimit(Order order) {
    OrderNode node{order.id, order.side, order.price, order.quantity, order.timestamp};

    if (order.side == Side::Buy) matchBuy(node);
    else matchSell(node);

    if (node.quantity > 0) addResting(node);
}

void OrderBook::processMarket(Order order) {
    OrderNode node{order.id, order.side, order.price, order.quantity, order.timestamp};

    if (order.side == Side::Buy) matchBuy(node);
    else matchSell(node);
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

void OrderBook::matchBuy(OrderNode& incoming) {
    while (incoming.quantity && !asks_.empty()) {
        auto best = asks_.begin();
        if (incoming.price && best->first > incoming.price) break;

        auto &queue = best->second.queue;

        while (incoming.quantity && !queue.empty()) {
            auto &rest = queue.front();

            if (rest.quantity == 0) {
                queue.pop_front();
                continue;
            }

            Quantity traded = std::min(incoming.quantity, rest.quantity);
            incoming.quantity -= traded;
            rest.quantity -= traded;

            trades_.push_back({incoming.id, rest.id, rest.price, traded, incoming.ts});

            if (rest.quantity == 0) {
                queue.pop_front();
            }
        }

        if (queue.empty()) asks_.erase(best);
    }
}

void OrderBook::matchSell(OrderNode& incoming) {
    while (incoming.quantity && !bids_.empty()) {
        auto best = bids_.begin();
        if (incoming.price && best->first < incoming.price) break;

        auto &queue = best->second.queue;

        while (incoming.quantity && !queue.empty()) {
            auto &rest = queue.front();

            if (rest.quantity == 0) {
                queue.pop_front();
                continue;
            }

            Quantity traded = std::min(incoming.quantity, rest.quantity);
            incoming.quantity -= traded;
            rest.quantity -= traded;

            trades_.push_back({incoming.id, rest.id, rest.price, traded, incoming.ts});

            if (rest.quantity == 0) {
                queue.pop_front();
            }
        }

        if (queue.empty()) bids_.erase(best);
    }
}

}
