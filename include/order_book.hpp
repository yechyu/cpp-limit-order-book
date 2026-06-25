
#pragma once

#include "order.hpp"
#include <deque>
#include <map>
#include <unordered_map>
#include <vector>

namespace lob {

class OrderBook {
public:
    void submit(const Order& order);

    const std::vector<Trade>& recentTrades() const;
    void clearRecentTrades();

    std::size_t restingOrderCount() const;

private:
    struct OrderNode {
        OrderId id{};
        Side side{};
        Price price{};
        Quantity quantity{};
        Timestamp ts{};
    };

    struct PriceLevel {
        std::deque<OrderNode> queue;
        Quantity volume{};
    };

    using BidBook = std::map<Price, PriceLevel, std::greater<>>;
    using AskBook = std::map<Price, PriceLevel, std::less<>>;

    struct IndexEntry {
        Side side{};
        Price price{};
    };

    void processLimit(Order order);
    void processMarket(Order order);
    void processCancel(OrderId id);

    void matchBuy(OrderNode& incoming);
    void matchSell(OrderNode& incoming);

    void addResting(const OrderNode& node);

    BidBook bids_;
    AskBook asks_;

    std::unordered_map<OrderId, IndexEntry> index_;
    std::vector<Trade> trades_;
};

}
