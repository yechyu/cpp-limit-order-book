#include "fast_order_book.hpp"
#include <algorithm>
#include <bit>
#include <stdexcept>

namespace lob {

namespace {
std::size_t nextPowerOfTwo(std::size_t value) {
    return std::bit_ceil(std::max<std::size_t>(value, 16));
}
}  // namespace

FastOrderBook::FastOrderBook() : FastOrderBook(Config{}) {}

FastOrderBook::FastOrderBook(const Config& config)
    : minPrice_(config.minPrice), maxPrice_(config.maxPrice) {
    if (config.maxPrice < config.minPrice) throw std::invalid_argument("empty price band");
    const auto span = static_cast<std::int64_t>(config.maxPrice) - config.minPrice + 1;
    if (span > (1ll << 26)) throw std::invalid_argument("price band too wide for a flat ladder");
    levelCount_ = static_cast<std::uint32_t>(span);
    bids_.resize(levelCount_);
    asks_.resize(levelCount_);
    bidBits_.assign((levelCount_ + 63) / 64, 0);
    askBits_.assign((levelCount_ + 63) / 64, 0);
    bestBid_ = -1;
    bestAsk_ = levelCount_;

    // Value-initialise the whole pool so its pages are faulted in here, not on
    // the first submissions that reach a fresh page.
    nodes_.resize(std::max<std::size_t>(config.orderCapacity, 1));
    const auto slots = nextPowerOfTwo(2 * std::max<std::size_t>(config.orderCapacity, 1));
    slots_.assign(slots, Slot{});
    slotMask_ = slots - 1;
    slotShift_ = 64u - static_cast<unsigned>(std::countr_zero(slots));
    trades_.reserve(std::max<std::size_t>(config.tradeCapacity, 1));
}

void FastOrderBook::submit(const Order& order) {
    switch (order.type) {
        case OrderType::Limit: {
            if (order.price != 0 && !inBand(order.price)) throw std::out_of_range("limit price outside configured band");
            Quantity quantity = order.quantity;
            if (order.side == Side::Buy) matchBuy(order, quantity);
            else matchSell(order, quantity);
            if (quantity) rest(order, quantity);
            break;
        }
        case OrderType::Market: {
            Quantity quantity = order.quantity;
            Order unlimited = order;
            unlimited.price = 0;
            if (order.side == Side::Buy) matchBuy(unlimited, quantity);
            else matchSell(unlimited, quantity);
            break;
        }
        case OrderType::Cancel: cancel(order.cancelTarget); break;
    }
}

// ---- Matching -------------------------------------------------------------

void FastOrderBook::matchBuy(const Order& incoming, Quantity& quantity) {
    const std::int64_t limit = incoming.price ? incoming.price - minPrice_ : levelCount_ - 1;
    while (quantity && bestAsk_ < levelCount_ && bestAsk_ <= limit) {
        auto& level = asks_[static_cast<std::size_t>(bestAsk_)];
        const Price price = static_cast<Price>(bestAsk_ + minPrice_);
        while (quantity && level.head != kNil) {
            const std::uint32_t index = level.head;
            Node& rest = nodes_[index];
            const Quantity traded = std::min(quantity, rest.quantity);
            quantity -= traded;
            rest.quantity -= traded;
            level.volume -= traded;
            trades_.push_back({incoming.id, rest.id, price, traded, incoming.timestamp});
            if (rest.quantity == 0) {
                indexErase(rest.id);
                unlink(asks_, index);
                freeNode(index);
            }
        }
        if (level.head == kNil) {
            clearBit(askBits_, static_cast<std::uint32_t>(bestAsk_));
            bestAsk_ = nextAskAtOrAbove(bestAsk_ + 1);
        }
    }
}

void FastOrderBook::matchSell(const Order& incoming, Quantity& quantity) {
    // A sell limit below the band can never be inside it; 0 means unlimited.
    const std::int64_t limit = incoming.price ? incoming.price - minPrice_ : 0;
    while (quantity && bestBid_ >= 0 && bestBid_ >= limit) {
        auto& level = bids_[static_cast<std::size_t>(bestBid_)];
        const Price price = static_cast<Price>(bestBid_ + minPrice_);
        while (quantity && level.head != kNil) {
            const std::uint32_t index = level.head;
            Node& rest = nodes_[index];
            const Quantity traded = std::min(quantity, rest.quantity);
            quantity -= traded;
            rest.quantity -= traded;
            level.volume -= traded;
            trades_.push_back({incoming.id, rest.id, price, traded, incoming.timestamp});
            if (rest.quantity == 0) {
                indexErase(rest.id);
                unlink(bids_, index);
                freeNode(index);
            }
        }
        if (level.head == kNil) {
            clearBit(bidBits_, static_cast<std::uint32_t>(bestBid_));
            bestBid_ = nextBidAtOrBelow(bestBid_ - 1);
        }
    }
}

void FastOrderBook::rest(const Order& order, Quantity quantity) {
    const auto offset = static_cast<std::uint32_t>(order.price - minPrice_);
    const std::uint32_t index = allocNode();
    Node& node = nodes_[index];
    node = Node{order.id, quantity, kNil, kNil, offset, order.side};

    auto& levels = order.side == Side::Buy ? bids_ : asks_;
    Level& level = levels[offset];
    node.prev = level.tail;
    if (level.tail != kNil) nodes_[level.tail].next = index;
    else level.head = index;
    level.tail = index;
    level.volume += quantity;

    if (order.side == Side::Buy) {
        setBit(bidBits_, offset);
        if (static_cast<std::int64_t>(offset) > bestBid_) bestBid_ = offset;
    } else {
        setBit(askBits_, offset);
        if (static_cast<std::int64_t>(offset) < bestAsk_) bestAsk_ = offset;
    }
    indexInsert(order.id, index);
}

void FastOrderBook::cancel(OrderId id) {
    const std::uint32_t index = indexFind(id);
    if (index == kNil) return;
    const Node& node = nodes_[index];
    const std::uint32_t offset = node.level;
    const bool buy = node.side == Side::Buy;
    auto& levels = buy ? bids_ : asks_;
    levels[offset].volume -= node.quantity;
    indexErase(id);
    unlink(levels, index);
    freeNode(index);
    if (levels[offset].head != kNil) return;
    if (buy) {
        clearBit(bidBits_, offset);
        if (offset == bestBid_) bestBid_ = nextBidAtOrBelow(static_cast<std::int64_t>(offset) - 1);
    } else {
        clearBit(askBits_, offset);
        if (offset == bestAsk_) bestAsk_ = nextAskAtOrAbove(static_cast<std::int64_t>(offset) + 1);
    }
}

// ---- Node pool ------------------------------------------------------------

std::uint32_t FastOrderBook::allocNode() {
    if (freeHead_ != kNil) {
        const std::uint32_t index = freeHead_;
        freeHead_ = nodes_[index].next;
        return index;
    }
    if (used_ == nodes_.size()) {
        if (nodes_.size() >= kNil / 2) throw std::length_error("order pool exhausted");
        nodes_.resize(nodes_.size() * 2);  // growth only when the configured capacity is exceeded
    }
    return used_++;
}

void FastOrderBook::freeNode(std::uint32_t index) {
    nodes_[index].next = freeHead_;
    freeHead_ = index;
}

void FastOrderBook::unlink(std::vector<Level>& levels, std::uint32_t index) {
    Node& node = nodes_[index];
    Level& level = levels[node.level];
    if (node.prev != kNil) nodes_[node.prev].next = node.next;
    else level.head = node.next;
    if (node.next != kNil) nodes_[node.next].prev = node.prev;
    else level.tail = node.prev;
}

// ---- Occupancy bitmaps ----------------------------------------------------

std::int64_t FastOrderBook::nextAskAtOrAbove(std::int64_t from) const {
    if (from >= levelCount_) return levelCount_;
    std::size_t word = static_cast<std::size_t>(from) >> 6;
    std::uint64_t bits = askBits_[word] & (~0ull << (from & 63));
    while (true) {
        if (bits) {
            const auto found = static_cast<std::int64_t>((word << 6) + std::countr_zero(bits));
            return found < levelCount_ ? found : levelCount_;
        }
        if (++word == askBits_.size()) return levelCount_;
        bits = askBits_[word];
    }
}

std::int64_t FastOrderBook::nextBidAtOrBelow(std::int64_t from) const {
    if (from < 0) return -1;
    std::size_t word = static_cast<std::size_t>(from) >> 6;
    const unsigned bit = static_cast<unsigned>(from & 63);
    std::uint64_t bits = bidBits_[word] & (bit == 63 ? ~0ull : ((1ull << (bit + 1)) - 1));
    while (true) {
        if (bits) return static_cast<std::int64_t>((word << 6) + 63 - std::countl_zero(bits));
        if (word == 0) return -1;
        bits = bidBits_[--word];
    }
}

// ---- Open-addressing ID index ---------------------------------------------

std::size_t FastOrderBook::slotFor(OrderId id) const {
    return static_cast<std::size_t>((id * 0x9E3779B97F4A7C15ull) >> slotShift_);  // Fibonacci hashing
}

std::uint32_t FastOrderBook::indexFind(OrderId id) const {
    for (std::size_t i = slotFor(id);; i = (i + 1) & slotMask_) {
        const Slot& slot = slots_[i];
        if (slot.node == kNil) return kNil;
        if (slot.key == id) return slot.node;
    }
}

void FastOrderBook::indexInsert(OrderId id, std::uint32_t node) {
    if (2 * (indexSize_ + 1) > slots_.size()) indexGrow();  // keep load factor <= 0.5
    for (std::size_t i = slotFor(id);; i = (i + 1) & slotMask_) {
        Slot& slot = slots_[i];
        if (slot.node == kNil) { slot = {id, node}; ++indexSize_; return; }
        if (slot.key == id) { slot.node = node; return; }  // same semantics as map[id] = ...
    }
}

void FastOrderBook::indexErase(OrderId id) {
    std::size_t hole = slotFor(id);
    while (true) {
        if (slots_[hole].node == kNil) return;
        if (slots_[hole].key == id) break;
        hole = (hole + 1) & slotMask_;
    }
    // Backward-shift deletion: pull later entries of the probe run into the
    // hole so lookups never need tombstones.
    for (std::size_t next = (hole + 1) & slotMask_;; next = (next + 1) & slotMask_) {
        Slot& candidate = slots_[next];
        if (candidate.node == kNil) break;
        const std::size_t home = slotFor(candidate.key);
        if (((next - home) & slotMask_) >= ((next - hole) & slotMask_)) {
            slots_[hole] = candidate;
            hole = next;
        }
    }
    slots_[hole].node = kNil;
    --indexSize_;
}

void FastOrderBook::indexGrow() {
    std::vector<Slot> old;
    old.swap(slots_);
    slots_.assign(old.size() * 2, Slot{});
    slotMask_ = slots_.size() - 1;
    slotShift_ = 64u - static_cast<unsigned>(std::countr_zero(slots_.size()));
    indexSize_ = 0;
    for (const Slot& slot : old) {
        if (slot.node != kNil) indexInsert(slot.key, slot.node);
    }
}

}  // namespace lob
