// Counts global heap allocations while orders are submitted. The flat-ladder
// engine must make none after construction; the list baseline is reported for
// comparison. Not built with sanitizers, which replace operator new.
#include "fast_order_book.hpp"
#include "generator.hpp"
#include "order_book.hpp"
#include <cstdlib>
#include <iostream>
#include <new>

namespace {
std::size_t allocations = 0;
bool counting = false;
}  // namespace

void* operator new(std::size_t size) {
    if (counting) ++allocations;
    if (void* p = std::malloc(size ? size : 1)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

namespace {
template <class Book>
std::size_t countAllocations(Book& book, const std::vector<lob::Order>& orders) {
    allocations = 0;
    counting = true;
    for (const auto& order : orders) {
        book.submit(order);
        book.clearRecentTrades();
    }
    counting = false;
    return allocations;
}
}  // namespace

int main() {
    lob::RandomOrderGenerator generator(42);
    const auto orders = generator.generateMixed(1000000);

    lob::FastOrderBook fast;  // default capacities: 65,536 orders, 4,096 trades per submit
    const auto fastAllocations = countAllocations(fast, orders);

    lob::OrderBook baseline;
    const auto baselineAllocations = countAllocations(baseline, orders);

    std::cout << "heap allocations over 1,000,000 mixed submissions: flat-ladder " << fastAllocations
              << ", list baseline " << baselineAllocations << '\n';
    if (fastAllocations != 0) {
        std::cerr << "flat-ladder engine allocated on the hot path\n";
        return 1;
    }
    std::cout << "hot-path allocation check passed\n";
}
