#pragma once
#include "fast_order_book.hpp"
#include <atomic>
#include <chrono>
#include <deque>
#include <memory>
#include <string>
#include <unordered_map>

namespace lob::net {
using Clock = std::chrono::steady_clock;
struct Limits {
    std::size_t queueCapacity = 256, replayCapacity = 64, maxSessions = 64;
    std::size_t maxOrders = 16384, maxClients = 64, maxOutputBytes = 65536;
};
struct Peer {
    explicit Peer(std::uint64_t value) : id(value) {}
    const std::uint64_t id;
    std::atomic<bool> connected{true};
    std::string session; // matching-worker ownership only
};
struct Request { std::shared_ptr<Peer> peer; std::string line; Clock::time_point admitted; };
struct Response { std::uint64_t peerId; std::string bytes; };
class SessionEngine {
public:
    explicit SessionEngine(Limits limits) : limits_(limits) {}
    Response handle(const Request& request);
private:
    struct Cached { std::uint64_t sequence; std::string request, response; };
    struct Session {
        std::uint64_t next = 1;
        std::weak_ptr<Peer> active;
        std::deque<Cached> replay;
        std::unordered_map<OrderId, OrderId> orders; // client -> engine IDs
    };
    struct Live { std::string session; OrderId clientId; Quantity quantity; };
    Limits limits_;
    FastOrderBook book_;  // flat price ladder; limits outside its band are rejected
    std::unordered_map<std::string, Session> sessions_;
    std::unordered_map<OrderId, Live> live_;
    std::uint64_t execution_ = 0, nextOrder_ = 1;
};
}
