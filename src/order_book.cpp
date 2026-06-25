
#include "order_book.hpp"
#include <algorithm>

namespace lob {

void OrderBook::submit(const Order& order) {
    switch(order.type) {
        case OrderType::Limit: processLimit(order); break;
        case OrderType::Market: processMarket(order); break;
        case OrderType::Cancel: processCancel(order.cancelTarget); break;
    }
}

const std::vector<Trade>& OrderBook::recentTrades() const {
    return trades_;
}

void OrderBook::clearRecentTrades() {
    trades_.clear();
}

std::size_t OrderBook::restingOrderCount() const {
    return index_.size();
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

void OrderBook::processCancel(OrderId id) {
    auto it = index_.find(id);
    if (it == index_.end()) {
        return;
    }

    if (it->second.side == Side::Buy) {
        auto level = bids_.find(it->second.price);
        if (level == bids_.end()) {
            return;
        }

        for (auto &o : level->second.queue) {
            if (o.id == id) {
                level->second.volume -= o.quantity;
                o.quantity = 0;
                break;
            }
        }
    } else {
        auto level = asks_.find(it->second.price);
        if (level == asks_.end()) {
            return;
        }

        for (auto &o : level->second.queue) {
            if (o.id == id) {
                level->second.volume -= o.quantity;
                o.quantity = 0;
                break;
            }
        }
    }

    index_.erase(it);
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

    index_[node.id] = {node.side, node.price};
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
                index_.erase(rest.id);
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
                index_.erase(rest.id);
                queue.pop_front();
            }
        }

        if (queue.empty()) bids_.erase(best);
    }
}

}
