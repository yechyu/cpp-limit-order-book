
#pragma once

#include "order.hpp"
#include <list>
#include <map>
#include <unordered_map>
#include <vector>

namespace lob {

class OrderBook {
public:
    OrderBook() = default;
    OrderBook(const OrderBook& other);
    OrderBook& operator=(const OrderBook& other);
    OrderBook(OrderBook&&) noexcept = default;
    OrderBook& operator=(OrderBook&&) noexcept = default;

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
        std::list<OrderNode> queue;
        Quantity volume{};
    };

    using BidBook = std::map<Price, PriceLevel, std::greater<>>;
    using AskBook = std::map<Price, PriceLevel, std::less<>>;

    struct IndexEntry {
        PriceLevel* level{};
        std::list<OrderNode>::iterator order;
    };

    void rebuildIndex();
    void swap(OrderBook& other) noexcept;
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
