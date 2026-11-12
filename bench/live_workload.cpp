#include "fast_order_book.hpp"
#include "order_book.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace {
using namespace lob;
using Clock=std::chrono::steady_clock;
void require(bool value,const char* reason) { if (!value) throw std::runtime_error(reason); }
struct Entry { Order order;std::size_t position; };
struct Fixture { std::vector<Order> preload,stream; };
Fixture generate(std::size_t cycles,unsigned percent,std::size_t depth,std::size_t levels) {
    Fixture fixture;OrderBook shadow;std::mt19937_64 random(42);OrderId next=1;
    std::unordered_map<OrderId,Entry> active;std::vector<OrderId> ids;
    auto add=[&](Order order) {
        shadow.clearRecentTrades();shadow.submit(order);
        require(shadow.recentTrades().empty(),"replacement crossed the spread");
        active.emplace(order.id,Entry{order,ids.size()});ids.push_back(order.id);
    };
    for (auto side:{Side::Buy,Side::Sell}) for (std::size_t level=0;level<levels;++level)
        for (std::size_t i=0;i<depth;++i) {
            const Price price=side==Side::Buy?9990-static_cast<Price>(level):10010+static_cast<Price>(level);
            Order order{next++,OrderType::Limit,side,price,1,next};fixture.preload.push_back(order);add(order);
        }
    for (std::size_t cycle=0;cycle<cycles;++cycle) {
        Order command;command.id=next++;command.timestamp=next;
        const bool cancel=random()%100<percent;
        command.type=cancel?OrderType::Cancel:OrderType::Market;
        command.quantity=1;command.side=random()%2?Side::Buy:Side::Sell;
        if (cancel) command.cancelTarget=ids[random()%ids.size()];
        shadow.clearRecentTrades();const auto before=shadow.restingOrderCount();shadow.submit(command);
        const auto removed=cancel?command.cancelTarget:shadow.recentTrades().at(0).resting;
        require(shadow.restingOrderCount()+1==before,"selected command did not remove one live order");
        auto entry=active.at(removed);auto replacement=entry.order;
        const auto last=ids.back();ids[entry.position]=last;active.at(last).position=entry.position;
        ids.pop_back();active.erase(removed);
        replacement.id=next++;replacement.timestamp=next;
        fixture.stream.push_back(command);fixture.stream.push_back(replacement);add(replacement);
    }
    return fixture;
}
double quantile(std::vector<double> samples,unsigned percentile) {
    if (samples.empty()) return 0;
    std::sort(samples.begin(),samples.end());return samples[(samples.size()*percentile+99)/100-1];
}
}
template <class Book> int replay(const Fixture& fixture,std::size_t cycles,std::size_t percent,std::size_t depth,std::size_t levels,const char* engine);
int main(int argc,char** argv) {
    std::array<std::size_t,4> options{50000,80,256,16};
    if (argc>6) return 1;
    bool list=false;
    if (argc==6) { const std::string engine=argv[5]; if (engine=="list") list=true; else if (engine!="flat") return 1; --argc; }
    for (int i=1;i<argc;++i) {
        std::string text=argv[i];auto p=std::from_chars(text.data(),text.data()+text.size(),options[i-1]);
        if (p.ec!=std::errc{} || p.ptr!=text.data()+text.size()) return 1;
    }
    const auto [cycles,percent,depth,levels]=options;
    if (!cycles || cycles>1000000 || percent>100 || !depth || !levels || levels>1024 || depth>262144/(2*levels)) return 1;
    try {
        const auto fixture=generate(cycles,static_cast<unsigned>(percent),depth,levels);
        return list?replay<OrderBook>(fixture,cycles,percent,depth,levels,"list"):replay<FastOrderBook>(fixture,cycles,percent,depth,levels,"flat");
    } catch (const std::exception& e) { std::cerr<<e.what()<<'\n';return 1; }
}
template <class Book> int replay(const Fixture& fixture,std::size_t cycles,std::size_t percent,std::size_t depth,std::size_t levels,const char* engine) {
    {
        Book timed;for (const auto& o:fixture.preload) timed.submit(o);
        const auto start=Clock::now();
        for (const auto& order:fixture.stream) {timed.submit(order);timed.clearRecentTrades();}
        const auto seconds=std::chrono::duration<double>(Clock::now()-start).count();
        require(timed.restingOrderCount()==fixture.preload.size(),"throughput replay changed the book depth");
        Book sampled;for (const auto& o:fixture.preload) sampled.submit(o);
        std::array<std::vector<double>,3> latency;
        std::array<std::size_t,3> counts{};std::size_t hits=0;
        for (const auto& order:fixture.stream) {
            const auto kind=static_cast<std::size_t>(order.type);const auto before=sampled.restingOrderCount();
            if (counts[kind]++%8==0) {
                const auto begin=Clock::now();sampled.submit(order);
                latency[kind].push_back(std::chrono::duration<double,std::nano>(Clock::now()-begin).count());
            } else sampled.submit(order);
            if (order.type==OrderType::Cancel && sampled.restingOrderCount()+1==before) ++hits;
            if (order.type==OrderType::Market) require(sampled.recentTrades().size()==1,"market command did not fill");
            sampled.clearRecentTrades();
        }
        require(hits==counts[2],"cancellation miss in live-order workload");
        require(sampled.restingOrderCount()==fixture.preload.size(),"sample replay changed depth");
        std::cout<<"cycles,cancel_replace_percent,queue_depth,price_levels,resting_orders,submissions,cancel_requests,successful_cancels,market_orders,limit_orders,throughput,limit_p99_ns,market_p99_ns,cancel_p99_ns,seed,engine\n"
          <<cycles<<','<<percent<<','<<depth<<','<<levels<<','<<fixture.preload.size()<<','<<fixture.stream.size()<<','
          <<counts[2]<<','<<hits<<','<<counts[1]<<','<<counts[0]<<','<<fixture.stream.size()/seconds<<','
          <<quantile(latency[0],99)<<','<<quantile(latency[1],99)<<','<<quantile(latency[2],99)<<",42,"<<engine<<"\n";
    }
    return 0;
}
