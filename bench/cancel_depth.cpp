#include "fast_order_book.hpp"
#include "order_book.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;
using Nanoseconds = std::chrono::duration<double, std::nano>;

lob::Order resting(lob::OrderId id) {
    return {id, lob::OrderType::Limit, lob::Side::Buy, 10000, 1, id};
}

lob::Order cancellation(lob::OrderId target) {
    return {.type = lob::OrderType::Cancel, .cancelTarget = target};
}

// A fresh book is built for every sample. Size the flat engine to the fixture
// (one price, `depth` orders) as a long-lived engine would be sized to its
// instrument; its 6 MB default buffers would otherwise be cache-cold per sample.
template <class Book>
Book makeBook(std::size_t depth) {
    if constexpr (std::is_same_v<Book, lob::FastOrderBook>) {
        lob::FastOrderBook::Config config;
        config.minPrice = 9936;
        config.maxPrice = 10063;
        config.orderCapacity = depth;
        config.tradeCapacity = 4;
        return lob::FastOrderBook(config);
    } else {
        return Book{};
    }
}

template <class Book>
void populate(Book& book, std::size_t depth) {
    for (std::size_t i = 1; i <= depth; ++i) {
        book.submit(resting(i));
    }
}

void require(bool condition, std::string_view message) {
    if (!condition) throw std::runtime_error(std::string(message));
}

double percentile(const std::vector<double>& sorted, std::size_t value) {
    return sorted[(sorted.size() * value + 99) / 100 - 1];
}

void report(std::string_view operation, std::size_t depth, std::string_view position,
            std::vector<double> samples) {
    std::sort(samples.begin(), samples.end());
    std::cout << operation << ',' << depth << ',' << position << ',' << samples.size()
              << ',' << percentile(samples, 50) << ',' << percentile(samples, 99) << '\n';
}

template <class Book>
void measureCancellation(std::size_t depth, std::size_t target, std::string_view position,
                         std::size_t sampleCount) {
    std::vector<double> samples;
    samples.reserve(sampleCount);
    constexpr std::size_t warmupCount = 50;

    for (std::size_t sample = 0; sample < warmupCount + sampleCount; ++sample) {
        Book book = makeBook<Book>(depth);
        populate(book, depth);
        const auto order = cancellation(target);
        const auto start = Clock::now();
        book.submit(order);
        const auto end = Clock::now();

        // Check the cancellation outside the timing interval.
        require(book.restingOrderCount() == depth - 1, "cancel did not remove a live order");
        require(book.recentTrades().empty(), "cancellation must not execute trades");
        if (sample >= warmupCount) samples.push_back(Nanoseconds(end - start).count());
    }
    report("cancel_live", depth, position, std::move(samples));
}

template <class Book>
void measureCancelledPrefix(std::size_t depth, std::size_t sampleCount) {
    std::vector<double> samples;
    samples.reserve(sampleCount);
    constexpr std::size_t warmupCount = 50;

    for (std::size_t sample = 0; sample < warmupCount + sampleCount; ++sample) {
        Book book = makeBook<Book>(depth);
        populate(book, depth);
        for (std::size_t target = 1; target < depth; ++target) {
            book.submit(cancellation(target));
        }
        require(book.restingOrderCount() == 1, "expected one live order behind the cancelled prefix");

        // Cancellation and fixture construction are excluded. Time only the
        // first match, which has to discard the cancelled prefix.
        const lob::Order sell{depth + 1, lob::OrderType::Market, lob::Side::Sell, 0, 1, depth + 1};
        const auto start = Clock::now();
        book.submit(sell);
        const auto end = Clock::now();

        require(book.restingOrderCount() == 0, "matching left an unexpected resting order");
        require(book.recentTrades().size() == 1, "matching traded against a cancelled order");
        require(book.recentTrades().front().resting == depth, "matching violated the cancelled prefix");
        require(book.recentTrades().front().quantity == 1, "incorrect fill quantity");
        if (sample >= warmupCount) samples.push_back(Nanoseconds(end - start).count());
    }
    report("match_after_cancelled_prefix", depth, "tail", std::move(samples));
}

}  // namespace

template <class Book>
void runAll(std::size_t samples) {
    std::cout << "operation,queue_depth,position,samples,p50_ns,p99_ns\n";
    for (const auto depth : std::array<std::size_t, 3>{16, 256, 4096}) {
        measureCancellation<Book>(depth, 1, "front", samples);
        measureCancellation<Book>(depth, depth / 2 + 1, "middle", samples);
        measureCancellation<Book>(depth, depth, "tail", samples);
        measureCancelledPrefix<Book>(depth, samples);
    }
}

int main(int argc, char** argv) {
    std::size_t samples = 2000;
    const auto usage = [&] {
        std::cerr << "Usage: " << argv[0] << " [positive sample count] [flat|list]\n";
        return 1;
    };
    if (argc > 3) return usage();
    bool list = false;
    if (argc == 3) {
        const std::string_view engine = argv[2];
        if (engine == "list") list = true;
        else if (engine != "flat") return usage();
    }
    if (argc >= 2) {
        const std::string_view text = argv[1];
        const auto end = text.data() + text.size();
        const auto parsed = std::from_chars(text.data(), end, samples);
        if (parsed.ec != std::errc{} || parsed.ptr != end || samples == 0 || samples > 1000000) {
            std::cerr << "sample count must be between 1 and 1000000\n";
            return 1;
        }
    }

    try {
        if (list) runAll<lob::OrderBook>(samples);
        else runAll<lob::FastOrderBook>(samples);
    } catch (const std::exception& error) {
        std::cerr << "benchmark error: " << error.what() << '\n';
        return 1;
    }
}
