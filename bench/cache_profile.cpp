// Driver for cache profiling: generate the seed-42 mixed workload, then replay
// it into one engine. "none" only generates, so engine cost = engine - none:
//   valgrind --tool=cachegrind --cache-sim=yes --branch-sim=yes ./cache_profile 1000000 flat
#include "fast_order_book.hpp"
#include "generator.hpp"
#include "order_book.hpp"
#include <charconv>
#include <cstring>
#include <iostream>

template <class Book>
[[gnu::noinline]] std::size_t replay(const std::vector<lob::Order>& orders) {
    Book book;
    std::size_t trades = 0;
    for (const auto& order : orders) {
        book.submit(order);
        trades += book.recentTrades().size();
        book.clearRecentTrades();
    }
    return trades + book.restingOrderCount();
}

int main(int argc, char** argv) {
    std::size_t count = 1000000;
    if (argc < 3 || std::from_chars(argv[1], argv[1] + std::strlen(argv[1]), count).ec != std::errc{}) {
        std::cerr << "Usage: " << argv[0] << " <orders> flat|list|none\n";
        return 1;
    }
    const auto orders = lob::RandomOrderGenerator(42).generateMixed(count);
    if (std::strcmp(argv[2], "none") == 0) { std::cout << orders.size() << '\n'; return 0; }
    const bool flat = std::strcmp(argv[2], "flat") == 0;
    std::cout << (flat ? replay<lob::FastOrderBook>(orders) : replay<lob::OrderBook>(orders)) << '\n';
}
