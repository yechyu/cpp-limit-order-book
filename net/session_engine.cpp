#include "session_engine.hpp"
#include <charconv>
#include <cctype>
#include <limits>
#include <sstream>
#include <vector>

namespace lob::net {
namespace {
std::vector<std::string> tokens(const std::string& line) {
    std::istringstream input(line); std::vector<std::string> result;
    for (std::string part; input >> part;) result.push_back(std::move(part));
    return result;
}
template<class T> bool number(const std::string& s, T& value) {
    auto p = std::from_chars(s.data(), s.data()+s.size(), value);
    return !s.empty() && p.ec == std::errc{} && p.ptr == s.data()+s.size();
}
bool sessionName(const std::string& s) {
    if (s.empty() || s.size() > 32) return false;
    for (unsigned char c : s) if (!std::isalnum(c) && c!='_' && c!='-') return false;
    return true;
}
}
Response SessionEngine::handle(const Request& request) {
    const auto& peer = request.peer;
    const auto t = tokens(request.line);
    const auto reply = [&](std::string value) { return Response{peer->id, std::move(value)}; };
    if (t.empty()) return reply("ERROR FORMAT\n");
    if (t[0] == "HELLO") {
        std::uint64_t ack = 0;
        if (t.size()!=3 || !sessionName(t[1]) || !number(t[2],ack) || !peer->session.empty())
            return reply("ERROR HELLO\n");
        auto found = sessions_.find(t[1]);
        if (found == sessions_.end()) {
            if (ack) return reply("ERROR UNKNOWN_SESSION\n");
            if (sessions_.size() == limits_.maxSessions) return reply("ERROR SESSION_CAPACITY\n");
            found = sessions_.try_emplace(t[1]).first;
        }
        auto& session = found->second;
        if (auto active = session.active.lock(); active && active->connected.load())
            return reply("ERROR SESSION_IN_USE\n");
        if (ack >= session.next) return reply("ERROR ACK_AHEAD\n");
        const auto oldest = session.replay.empty() ? session.next : session.replay.front().sequence;
        if (ack < session.next-1 && ack+1 < oldest)
            return reply("ERROR RECOVERY_WINDOW_EXPIRED " + std::to_string(oldest) + "\n");
        peer->session = t[1]; session.active = peer;
        std::string bytes = "WELCOME " + t[1] + " " + std::to_string(session.next) + " " + std::to_string(oldest) + "\n";
        for (const auto& cached : session.replay) if (cached.sequence > ack) bytes += cached.response;
        return reply(std::move(bytes));
    }
    if (peer->session.empty()) return reply("ERROR HELLO_REQUIRED\n");
    auto& session = sessions_.at(peer->session);
    std::uint64_t sequence = 0;
    if (t.size()<3 || t[0]!="REQ" || !number(t[1],sequence) || !sequence ||
        sequence == std::numeric_limits<std::uint64_t>::max()) return reply("ERROR FORMAT\n");
    if (sequence < session.next) {
        for (const auto& cached : session.replay) if (cached.sequence == sequence)
            return reply(cached.request == request.line ? cached.response : "ERROR SEQUENCE_CONFLICT\n");
        return reply("ERROR REPLAY_EXPIRED\n");
    }
    if (sequence > session.next) return reply("ERROR SEQUENCE_GAP " + std::to_string(session.next) + "\n");
    ++execution_;
    OrderId clientId = 0; Quantity quantity = 0, remaining = 0;
    Price price = 0; Side side = Side::Buy;
    std::uint64_t filled = 0; std::size_t trades = 0;
    std::string code = "INVALID";
    const bool identifier = t.size()>3 && number(t[3],clientId) && clientId;
    const bool isLimit = t[2]=="L", isMarket = t[2]=="M";
    bool valid = false;
    if (identifier && (isLimit || isMarket) && t.size()==(isLimit?7:6) && (t[4]=="B" || t[4]=="S")) {
        side = t[4]=="B" ? Side::Buy : Side::Sell;
        valid = number(t.back(),quantity) && quantity;
        if (isLimit) valid = valid && number(t[5],price) && price>0;
    } else if (identifier && (t[2]=="C" || t[2]=="Q") && t.size()==4) valid = true;
    if (valid) {
        auto existing = session.orders.find(clientId);
        if (t[2]=="Q") {
            code = existing == session.orders.end() ? "NOT_FOUND" : "OPEN";
            if (existing != session.orders.end()) remaining = live_.at(existing->second).quantity;
        } else if (t[2]=="C") {
            code = "NOT_FOUND";
            if (existing != session.orders.end()) {
                const auto id = existing->second;
                book_.submit({.type=OrderType::Cancel,.cancelTarget=id});
                live_.erase(id); session.orders.erase(existing); code = "CANCELLED";
            }
        } else if (existing != session.orders.end()) code = "DUPLICATE_ORDER";
        else if (isLimit && !book_.inBand(price)) code = "PRICE_BAND";
        else if (isLimit && book_.restingOrderCount() >= limits_.maxOrders) code = "ORDER_CAPACITY";
        else {
            const auto id = nextOrder_++;
            book_.clearRecentTrades();
            book_.submit({id,isLimit?OrderType::Limit:OrderType::Market,side,price,quantity,execution_});
            trades = book_.recentTrades().size();
            for (const auto& trade : book_.recentTrades()) {
                filled += trade.quantity;
                auto rest = live_.find(trade.resting);
                rest->second.quantity -= trade.quantity;
                if (!rest->second.quantity) {
                    sessions_.at(rest->second.session).orders.erase(rest->second.clientId);
                    live_.erase(rest);
                }
            }
            remaining = isLimit ? static_cast<Quantity>(quantity-filled) : 0;
            if (remaining) {
                session.orders.emplace(clientId,id);
                live_.emplace(id,Live{peer->session,clientId,remaining});
            }
            code = "ACCEPTED";
        }
    }
    const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-request.admitted).count();
    auto bytes = "R " + std::to_string(sequence) + " " + std::to_string(execution_) + " " + code + " " +
        std::to_string(clientId) + " " + std::to_string(filled) + " " + std::to_string(remaining) + " " +
        std::to_string(trades) + " " + std::to_string(elapsed) + "\n";
    session.replay.push_back({sequence,request.line,bytes});
    if (session.replay.size() > limits_.replayCapacity) session.replay.pop_front();
    ++session.next;
    return reply(std::move(bytes));
}
}
