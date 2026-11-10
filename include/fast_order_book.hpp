#pragma once

#include "order.hpp"
#include <cstddef>
#include <cstdint>
#include <vector>

namespace lob {

// Cache-friendly price-time matching engine with the same public behaviour as
// OrderBook (the std::map/std::list baseline).
//
//  * Price levels live in two flat arrays indexed by (price - minPrice), one per
//    side. A 64-bit occupancy bitmap per side finds the next non-empty level
//    with count-trailing/leading-zero instructions instead of tree walks.
//  * Resting orders live in a pre-allocated node pool. Each level is an
//    intrusive doubly linked FIFO of 32-bit pool indices, so cancel-by-ID
//    unlinks in O(1) without iterators or per-order heap nodes.
//  * The order-ID index is an open-addressing (linear probing, backward-shift
//    deletion) hash table sized up front.
//
// After construction, submit() performs no heap allocation unless a configured
// capacity (resting orders, index slots, trades per submit) is exceeded, in
// which case the affected buffer doubles once and is reused afterwards.
//
// Limit prices must lie inside [minPrice, maxPrice]; submit() throws
// std::out_of_range for a limit outside the band before changing any state.
// As in OrderBook, a limit price of 0 means "no price limit".
class FastOrderBook {
public:
    struct Config {
        Price minPrice = 0;
        Price maxPrice = 65535;
        std::size_t orderCapacity = 1u << 16;  // resting orders before growth
        std::size_t tradeCapacity = 1u << 12;  // trades retained before growth
    };

    FastOrderBook();
    explicit FastOrderBook(const Config& config);

    // Every member is an index-based vector, so copies are independent and
    // need no index rebuild. A moved-from book must be assigned before reuse.
    FastOrderBook(const FastOrderBook&) = default;
    FastOrderBook& operator=(const FastOrderBook&) = default;
    FastOrderBook(FastOrderBook&&) noexcept = default;
    FastOrderBook& operator=(FastOrderBook&&) noexcept = default;

    void submit(const Order& order);

    const std::vector<Trade>& recentTrades() const { return trades_; }
    void clearRecentTrades() { trades_.clear(); }
    std::size_t restingOrderCount() const { return indexSize_; }

    bool inBand(Price price) const { return price >= minPrice_ && price <= maxPrice_; }

private:
    static constexpr std::uint32_t kNil = 0xFFFFFFFFu;

    struct Node {
        OrderId id;
        Quantity quantity;
        std::uint32_t prev;
        std::uint32_t next;
        std::uint32_t level;  // price - minPrice
        Side side;
    };

    struct Level {
        std::uint32_t head = kNil;
        std::uint32_t tail = kNil;
        std::uint64_t volume = 0;
    };

    struct Slot {
        OrderId key;
        std::uint32_t node = kNil;  // kNil marks an empty slot
    };

    void matchBuy(const Order& incoming, Quantity& quantity);
    void matchSell(const Order& incoming, Quantity& quantity);
    void rest(const Order& order, Quantity quantity);
    void cancel(OrderId id);

    std::uint32_t allocNode();
    void freeNode(std::uint32_t index);
    void unlink(std::vector<Level>& levels, std::uint32_t index);

    // Bitmap helpers. Indices are level offsets in [0, levelCount_).
    static void setBit(std::vector<std::uint64_t>& bits, std::uint32_t i) { bits[i >> 6] |= 1ull << (i & 63); }
    static void clearBit(std::vector<std::uint64_t>& bits, std::uint32_t i) { bits[i >> 6] &= ~(1ull << (i & 63)); }
    std::int64_t nextAskAtOrAbove(std::int64_t from) const;  // returns levelCount_ if none
    std::int64_t nextBidAtOrBelow(std::int64_t from) const;  // returns -1 if none

    // Open-addressing ID index.
    std::size_t slotFor(OrderId id) const;
    std::uint32_t indexFind(OrderId id) const;
    void indexInsert(OrderId id, std::uint32_t node);
    void indexErase(OrderId id);
    void indexGrow();

    Price minPrice_;
    Price maxPrice_;
    std::uint32_t levelCount_;

    std::vector<Level> bids_;
    std::vector<Level> asks_;
    std::vector<std::uint64_t> bidBits_;
    std::vector<std::uint64_t> askBits_;
    std::int64_t bestBid_;  // -1 when empty
    std::int64_t bestAsk_;  // levelCount_ when empty

    std::vector<Node> nodes_;
    std::uint32_t freeHead_ = kNil;
    std::uint32_t used_ = 0;  // pool slots handed out at least once

    std::vector<Slot> slots_;
    std::size_t slotMask_ = 0;
    unsigned slotShift_ = 0;
    std::size_t indexSize_ = 0;

    std::vector<Trade> trades_;
};

}  // namespace lob
