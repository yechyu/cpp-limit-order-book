
#include "order_book.hpp"
#include <algorithm>
#include <iterator>
#include <utility>

namespace lob {

OrderBook::OrderBook(const OrderBook& other)
    : bids_(other.bids_), asks_(other.asks_), trades_(other.trades_) {
    rebuildIndex();
}

OrderBook& OrderBook::operator=(const OrderBook& other) {
    if (this != &other) {
        OrderBook copy(other);
        swap(copy);
    }
    return *this;
}

void OrderBook::swap(OrderBook& other) noexcept {
    bids_.swap(other.bids_);
    asks_.swap(other.asks_);
    index_.swap(other.index_);
    trades_.swap(other.trades_);
}

void OrderBook::rebuildIndex() {
    index_.clear();
    const auto addLevels = [this](auto& levels) {
        for (auto& [price, level] : levels) {
            (void)price;
            for (auto order = level.queue.begin(); order != level.queue.end(); ++order) {
                index_.emplace(order->id, IndexEntry{&level, order});
            }
        }
    };
    addLevels(bids_);
    addLevels(asks_);
}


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
    const auto found = index_.find(id);
    if (found == index_.end()) return;

    // Map nodes and list iterators remain stable when unrelated orders arrive.
    // Remove the order immediately; matching never has to sweep tombstones.
    auto& level = *found->second.level;
    const auto order = found->second.order;
    const auto side = order->side;
    const auto price = order->price;
    level.volume -= order->quantity;
    level.queue.erase(order);
    index_.erase(found);
    if (level.queue.empty()) {
        if (side == Side::Buy) bids_.erase(price);
        else asks_.erase(price);
    }
}

void OrderBook::addResting(const OrderNode& node) {
    const auto add = [this, &node](auto& levels) {
        auto& level = levels[node.price];
        level.queue.push_back(node);
        level.volume += node.quantity;
        index_[node.id] = {&level, std::prev(level.queue.end())};
    };
    if (node.side == Side::Buy) add(bids_);
    else add(asks_);
}

void OrderBook::matchBuy(OrderNode& incoming) {
    while (incoming.quantity && !asks_.empty()) {
        auto best = asks_.begin();
        if (incoming.price && best->first > incoming.price) break;

        auto &queue = best->second.queue;

        while (incoming.quantity && !queue.empty()) {
            auto &rest = queue.front();

            Quantity traded = std::min(incoming.quantity, rest.quantity);
            incoming.quantity -= traded;
            rest.quantity -= traded;
            best->second.volume -= traded;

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

            Quantity traded = std::min(incoming.quantity, rest.quantity);
            incoming.quantity -= traded;
            rest.quantity -= traded;
            best->second.volume -= traded;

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
