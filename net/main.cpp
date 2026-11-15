#include "gateway.hpp"
#include <charconv>
#include <iostream>
#include <string>
namespace {
static_assert(std::atomic<bool>::is_always_lock_free);
std::atomic<bool> stop{false};
void signalStop(int) { stop.store(true,std::memory_order_relaxed); }
}
int main(int argc,char** argv) {
    lob::net::Limits limits; unsigned int port=8081;
    const auto parse=[](const std::string& s,auto& value) {
        auto p=std::from_chars(s.data(),s.data()+s.size(),value);
        return !s.empty() && p.ec==std::errc{} && p.ptr==s.data()+s.size();
    };
    const auto usage=[] {
        std::cerr << "Usage: order_gateway [port] [--queue N] [--replay N] [--sessions N] [--orders N] [--clients N] [--out-bytes N]\n"; return 1;
    };
    if (argc>1 && (!parse(argv[1],port) || port>65535)) return usage();
    for (int i=2;i<argc;i+=2) {
        if (i+1>=argc) return usage();
        const std::string key=argv[i]; std::size_t value=0;
        if (!parse(argv[i+1],value) || !value) return usage();
        if (key=="--queue") limits.queueCapacity=value;
        else if (key=="--replay") limits.replayCapacity=value;
        else if (key=="--sessions") limits.maxSessions=value;
        else if (key=="--orders") limits.maxOrders=value;
        else if (key=="--clients") limits.maxClients=value;
        else if (key=="--out-bytes") limits.maxOutputBytes=value;
        else return usage();
    }
    if (limits.queueCapacity>4096 || limits.replayCapacity>128 || limits.maxSessions>256 ||
        limits.maxOrders>65536 || limits.maxClients>256 || limits.maxOutputBytes>1048576 ||
        limits.maxOutputBytes<limits.replayCapacity*256+256) return usage();
    std::signal(SIGTERM,signalStop); std::signal(SIGINT,signalStop); std::signal(SIGPIPE,SIG_IGN);
    try { lob::net::runGateway(static_cast<unsigned short>(port),limits,stop); }
    catch (const std::exception& error) { std::cerr<<error.what()<<'\n'; return 1; }
}
