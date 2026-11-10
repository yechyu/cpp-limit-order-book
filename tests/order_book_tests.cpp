#include "order_book.hpp"
#include "fast_order_book.hpp"
#include <algorithm>
#include <array>
#include <iostream>
#include <random>
#include <utility>
#include <vector>
#include <functional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using namespace lob;

void require(bool condition, std::string_view message) {
    if (!condition) throw std::runtime_error(std::string(message));
}

Order limit(OrderId id, Side side, Price price, Quantity quantity) {
    return {id, OrderType::Limit, side, price, quantity, id};
}

Order market(OrderId id, Side side, Quantity quantity) {
    return {id, OrderType::Market, side, 0, quantity, id};
}

Order cancel(OrderId target) {
    return {.type = OrderType::Cancel, .cancelTarget = target};
}

void expectTrade(const Trade& trade, OrderId aggressor, OrderId resting, Price price, Quantity quantity) {
    require(trade.aggressor == aggressor, "unexpected aggressor ID");
    require(trade.resting == resting, "wrong resting order or execution priority");
    require(trade.price == price, "trade must execute at the resting price");
    require(trade.quantity == quantity, "wrong fill quantity");
    require(trade.timestamp == aggressor, "trade must record the incoming timestamp");
}

template <class Book>
void priceAndFifoPriority(Side restingSide, Price betterPrice) {
    const Side aggressorSide = restingSide == Side::Buy ? Side::Sell : Side::Buy;
    Book book;
    book.submit(limit(1, restingSide, 100, 5));
    book.submit(limit(2, restingSide, betterPrice, 5));
    book.submit(limit(3, restingSide, betterPrice, 5));

    book.submit(market(4, aggressorSide, 12));

    const auto& trades = book.recentTrades();
    require(trades.size() == 3, "expected one trade against each resting order");
    expectTrade(trades[0], 4, 2, betterPrice, 5);
    expectTrade(trades[1], 4, 3, betterPrice, 5);
    expectTrade(trades[2], 4, 1, 100, 2);
    require(book.restingOrderCount() == 1, "partially filled order should remain open");
}

template <class Book>
void cancellationAfterPartialFill() {
    Book book;
    book.submit(limit(1, Side::Buy, 100, 8));
    book.submit(limit(2, Side::Buy, 100, 4));
    book.submit(market(3, Side::Sell, 3));
    require(book.recentTrades().size() == 1, "expected one partial fill");
    expectTrade(book.recentTrades()[0], 3, 1, 100, 3);

    book.submit(cancel(1));
    book.submit(cancel(1));
    book.submit(cancel(99));
    require(book.restingOrderCount() == 1, "only the uncancelled order should remain");

    book.clearRecentTrades();
    book.submit(market(4, Side::Sell, 10));
    require(book.recentTrades().size() == 1, "cancelled quantity must not trade");
    expectTrade(book.recentTrades()[0], 4, 2, 100, 4);
    require(book.restingOrderCount() == 0, "unfilled market quantity must not rest");
}

template <class Book>
void limitRemainderAndPriceBoundary() {
    Book book;
    book.submit(limit(1, Side::Sell, 99, 2));
    book.submit(limit(2, Side::Sell, 101, 2));
    book.submit(limit(3, Side::Buy, 100, 5));
    require(book.recentTrades().size() == 1, "buy limit must not cross above its limit price");
    expectTrade(book.recentTrades()[0], 3, 1, 99, 2);
    require(book.restingOrderCount() == 2, "both the unfilled ask and incoming limit remainder should rest");

    book.submit(cancel(1));
    book.clearRecentTrades();
    book.submit(market(4, Side::Sell, 3));
    require(book.recentTrades().size() == 1, "incoming limit remainder should be available");
    expectTrade(book.recentTrades()[0], 4, 3, 100, 3);
    require(book.restingOrderCount() == 1, "only the ask outside the limit should remain");
}


template <class Book>
void cancellationPositionsAndLevelReuse(Side side) {
    const auto opposite = side == Side::Buy ? Side::Sell : Side::Buy;
    Book book;
    for (OrderId id = 1; id <= 5; ++id) book.submit(limit(id, side, 100, 2));
    book.submit(cancel(1));
    book.submit(cancel(3));
    book.submit(cancel(5));
    book.submit(market(6, opposite, 4));
    require(book.recentTrades().size() == 2, "cancelled front/middle/tail must not execute");
    expectTrade(book.recentTrades()[0], 6, 2, 100, 2);
    expectTrade(book.recentTrades()[1], 6, 4, 100, 2);
    require(book.restingOrderCount() == 0, "level should be exhausted");
    book.submit(limit(7, side, 100, 1));
    book.submit(cancel(7));
    book.submit(limit(8, side, 100, 1));
    book.clearRecentTrades();
    book.submit(market(9, opposite, 1));
    require(book.recentTrades().size() == 1, "erased price level must be reusable");
    expectTrade(book.recentTrades()[0], 9, 8, 100, 1);
}

template <class Book>
void copyAndMoveKeepIndependentIndexes() {
    Book original;
    original.submit(limit(1, Side::Buy, 99, 5));
    original.submit(limit(2, Side::Sell, 101, 4));
    original.submit(market(3, Side::Buy, 1));
    Book copy(original);
    require(copy.recentTrades().size() == 1, "copy must retain recent trades");
    copy.submit(cancel(1));
    require(original.restingOrderCount() == 2, "copy cancellation changed original");
    Book assigned;
    assigned.submit(limit(100, Side::Buy, 1, 1));
    assigned = original;
    assigned.submit(cancel(2));
    require(original.restingOrderCount() == 2, "copy assignment shared an index");
    Book moved(std::move(copy));
    moved.submit(cancel(2));
    require(moved.restingOrderCount() == 0, "move constructor lost index validity");
    moved = std::move(assigned);
    moved.submit(cancel(1));
    require(moved.restingOrderCount() == 0, "move assignment lost index validity");
    original.clearRecentTrades();
    original.submit(market(4, Side::Buy, 3));
    expectTrade(original.recentTrades().at(0), 4, 2, 101, 3);
}

// Deliberately simple reference matcher: scan all live orders for the best
// price, choosing the first arrival on ties. It shares no index or queue code.
struct ReferenceBook {
    std::vector<Order> live;
    std::vector<Trade> trades;
    void submit(Order incoming) {
        trades.clear();
        if (incoming.type == OrderType::Cancel) {
            std::erase_if(live, [&](const Order& o) { return o.id == incoming.cancelTarget; });
            return;
        }
        while (incoming.quantity) {
            auto best = live.end();
            for (auto it = live.begin(); it != live.end(); ++it) {
                if (it->side == incoming.side) continue;
                if (incoming.type == OrderType::Limit &&
                    (incoming.side == Side::Buy ? it->price > incoming.price : it->price < incoming.price)) continue;
                if (best == live.end() ||
                    (incoming.side == Side::Buy ? it->price < best->price : it->price > best->price)) best = it;
            }
            if (best == live.end()) break;
            const auto quantity = std::min(incoming.quantity, best->quantity);
            trades.push_back({incoming.id, best->id, best->price, quantity, incoming.timestamp});
            incoming.quantity -= quantity;
            best->quantity -= quantity;
            if (!best->quantity) live.erase(best);
        }
        if (incoming.type == OrderType::Limit && incoming.quantity) live.push_back(incoming);
    }
};

template <class Book>
void differentialMatching(std::function<Book()> make) {
    for (unsigned seed = 0; seed < 10; ++seed) {
        std::mt19937 random(seed);
        Book book = make();
        ReferenceBook reference;
        const auto check = [&](Order order) {
            book.clearRecentTrades();
            book.submit(order);
            reference.submit(order);
            require(book.restingOrderCount() == reference.live.size(), "reference resting-count mismatch");
            require(book.recentTrades().size() == reference.trades.size(), "reference trade-count mismatch");
            for (std::size_t t = 0; t < reference.trades.size(); ++t) {
                const auto& expected = reference.trades[t];
                expectTrade(book.recentTrades()[t], expected.aggressor, expected.resting,
                            expected.price, expected.quantity);
            }
        };
        for (OrderId id = 1; id <= 10000; ++id) {
            const auto kind = random() % 10;
            const auto side = random() % 2 ? Side::Buy : Side::Sell;
            const auto quantity = 1 + random() % 20;
            if (kind < 6) check(limit(id, side, 95 + random() % 11, quantity));
            else if (kind < 8) check(market(id, side, quantity));
            else {
                const auto target = !reference.live.empty() && random() % 5
                    ? reference.live[random() % reference.live.size()].id : id + 10000;
                check(cancel(target));
            }
        }
        // Drain each side to compare any remaining quantities and FIFO order.
        check(market(10001, Side::Buy, 1000000));
        check(market(10002, Side::Sell, 1000000));
        require(reference.live.empty(), "reference drain did not finish");
    }
}

// Book-vs-book check: the fast engine must produce exactly the same trades and
// resting counts as the std::map/std::list baseline on a long random stream.
// Prices are spread over many bitmap words and land on word edges (0, 63, 64,
// band max) so the next-level scans cross word boundaries in both directions.
void fastMatchesBaseline(std::uint32_t seed, Price low, Price high, std::size_t capacity, std::size_t operations) {
    std::mt19937 random(seed);
    FastOrderBook::Config config;
    config.minPrice = low;
    config.maxPrice = high;
    config.orderCapacity = capacity;
    config.tradeCapacity = 1;
    FastOrderBook fast(config);
    OrderBook baseline;
    std::vector<OrderId> live;
    std::uniform_int_distribution<Price> price(low, high);
    for (OrderId id = 1; id <= operations; ++id) {
        const auto kind = random() % 10;
        const auto side = random() % 2 ? Side::Buy : Side::Sell;
        const Quantity quantity = 1 + random() % 50;
        Order order;
        if (kind < 6) {
            Price p = price(random);
            if (random() % 16 == 0) p = std::array<Price, 4>{low, high, low + 63, low + 64}[random() % 4];
            p = std::clamp(p, low, high);
            if (p == 0) p = 1;  // price 0 means "no limit" in both engines
            order = limit(id, side, p, quantity);
            live.push_back(id);
        } else if (kind < 8) {
            order = market(id, side, quantity);
        } else {
            const OrderId target = !live.empty() && random() % 4 ? live[random() % live.size()] : id + operations;
            order = cancel(target);
        }
        fast.clearRecentTrades();
        baseline.clearRecentTrades();
        fast.submit(order);
        baseline.submit(order);
        require(fast.restingOrderCount() == baseline.restingOrderCount(), "fast/baseline resting-count mismatch");
        const auto& a = fast.recentTrades();
        const auto& b = baseline.recentTrades();
        require(a.size() == b.size(), "fast/baseline trade-count mismatch");
        for (std::size_t t = 0; t < a.size(); ++t) {
            require(a[t].aggressor == b[t].aggressor && a[t].resting == b[t].resting &&
                    a[t].price == b[t].price && a[t].quantity == b[t].quantity &&
                    a[t].timestamp == b[t].timestamp, "fast/baseline trade mismatch");
        }
    }
}

void fastRejectsOutOfBandLimit() {
    FastOrderBook::Config config;
    config.minPrice = 100;
    config.maxPrice = 200;
    FastOrderBook book(config);
    book.submit(limit(1, Side::Sell, 150, 5));
    bool threw = false;
    try { book.submit(limit(2, Side::Buy, 201, 5)); } catch (const std::out_of_range&) { threw = true; }
    require(threw, "out-of-band limit must be rejected");
    require(book.recentTrades().empty() && book.restingOrderCount() == 1, "rejected limit must not change the book");
    book.submit(market(3, Side::Buy, 2));
    expectTrade(book.recentTrades().at(0), 3, 1, 150, 2);
}

}  // namespace

int main() {
    try {
        const auto runAll = [](auto make, const char* name) {
            using Book = decltype(make());
            priceAndFifoPriority<Book>(Side::Buy, 101);
            priceAndFifoPriority<Book>(Side::Sell, 99);
            cancellationAfterPartialFill<Book>();
            limitRemainderAndPriceBoundary<Book>();
            cancellationPositionsAndLevelReuse<Book>(Side::Buy);
            cancellationPositionsAndLevelReuse<Book>(Side::Sell);
            copyAndMoveKeepIndependentIndexes<Book>();
            differentialMatching<Book>(make);
            std::cout << name << ": deterministic regressions and 100,000 reference-matcher operations passed\n";
        };
        runAll([] { return OrderBook{}; }, "list baseline");
        runAll([] { return FastOrderBook{}; }, "flat-ladder engine");
        // Tiny initial capacities force pool, index and trade-buffer growth.
        runAll([] { FastOrderBook::Config c; c.orderCapacity = 2; c.tradeCapacity = 1; return FastOrderBook{c}; },
               "flat-ladder engine (forced growth)");
        fastRejectsOutOfBandLimit();
        fastMatchesBaseline(1, 1, 300, 4, 200000);         // dense, many bitmap words, forced growth
        fastMatchesBaseline(2, 0, 4095, 1 << 16, 200000);  // sparse levels, scans span empty words
        fastMatchesBaseline(3, 9950, 10050, 1 << 10, 200000);
        std::cout << "flat-ladder engine matched the list baseline on 600,000 random operations\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
