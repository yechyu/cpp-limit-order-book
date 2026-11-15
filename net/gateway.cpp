#include "gateway.hpp"
#include "bounded_queue.hpp"
#include <algorithm>
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <iostream>
#include <map>
#include <netinet/tcp.h>
#include <optional>
#include <poll.h>
#include <stdexcept>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace lob::net {
namespace {
constexpr std::size_t maxInput = 8192, maxFrame = 256, perTurn = 32;
void nonblocking(int fd) {
    const auto flags = fcntl(fd,F_GETFL,0);
    if (flags<0 || fcntl(fd,F_SETFL,flags|O_NONBLOCK)<0) throw std::runtime_error("fcntl failed");
}
struct Client {
    int fd;
    std::shared_ptr<Peer> peer;
    std::string input, output;
    std::optional<Request> pending;
    std::size_t inFlight = 0;
    bool readClosed = false, closeAfterWrite = false;
};
}
void runGateway(unsigned short port, Limits limits, std::atomic<bool>& stop) {
    int listener=-1; int wake[2]{-1,-1};
    std::map<std::uint64_t,Client> clients;
    BoundedQueue<Request> requests(limits.queueCapacity);
    BoundedQueue<Response> responses(limits.queueCapacity);
    std::thread worker;
    const auto cleanup = [&] {
        requests.close(); responses.close();
        if (worker.joinable()) worker.join();
        for (auto& [id,client] : clients) { (void)id; client.peer->connected=false; close(client.fd); }
        if (listener>=0) close(listener);
        for (auto fd : wake) if (fd>=0) close(fd);
    };
    try {
        listener=socket(AF_INET,SOCK_STREAM,0);
        if (listener<0) throw std::runtime_error("socket failed");
        int yes=1; setsockopt(listener,SOL_SOCKET,SO_REUSEADDR,&yes,sizeof(yes));
        sockaddr_in address{}; address.sin_family=AF_INET; address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
        address.sin_port=htons(port);
        if (bind(listener,reinterpret_cast<sockaddr*>(&address),sizeof(address))<0 || listen(listener,128)<0)
            throw std::runtime_error("bind/listen failed");
        nonblocking(listener);
        if (pipe(wake)<0) throw std::runtime_error("pipe failed");
        nonblocking(wake[0]); nonblocking(wake[1]);
        worker=std::thread([&] {
            SessionEngine engine(limits);
            while (auto request=requests.waitPop()) {
                if (!responses.waitPush(engine.handle(*request))) break;
                const char value=1;
                (void)write(wake[1],&value,1); // Full pipe already signals readiness.
            }
        });
        socklen_t size=sizeof(address); getsockname(listener,reinterpret_cast<sockaddr*>(&address),&size);
        std::cout << "LISTENING 127.0.0.1:" << ntohs(address.sin_port) << std::endl;
        std::uint64_t nextPeer=1;
        const auto disconnect = [&](std::uint64_t id) {
            const auto found=clients.find(id);
            if (found!=clients.end()) { found->second.peer->connected=false; close(found->second.fd); clients.erase(found); }
        };
        while (!stop.load(std::memory_order_relaxed)) {
            while (auto response=responses.tryPop()) {
                auto found=clients.find(response->peerId);
                if (found==clients.end()) continue;
                auto& client=found->second;
                if (client.inFlight) --client.inFlight;
                if (client.output.size()+response->bytes.size()>limits.maxOutputBytes) disconnect(found->first);
                else client.output+=response->bytes;
            }
            std::vector<std::uint64_t> retire;
            for (auto& [id,client] : clients) {
                for (std::size_t budget=0; budget<perTurn && !client.closeAfterWrite; ++budget) {
                    if (!client.pending) {
                        const auto end=client.input.find('\n');
                        if ((end==std::string::npos && client.input.size()>maxFrame) ||
                            (end!=std::string::npos && end>maxFrame)) {
                            client.output+="ERROR FRAME_LIMIT\n"; client.input.clear(); client.closeAfterWrite=true; break;
                        }
                        if (end==std::string::npos) break;
                        auto line=client.input.substr(0,end); client.input.erase(0,end+1);
                        if (!line.empty() && line.back()=='\r') line.pop_back();
                        client.pending=Request{client.peer,std::move(line),Clock::now()};
                    }
                    if (!requests.tryPush(*client.pending)) break;
                    client.pending.reset(); ++client.inFlight;
                }
                if (client.readClosed && !client.pending && !client.input.empty() && client.input.find('\n')==std::string::npos) {
                    client.output+="ERROR TRUNCATED\n"; client.input.clear(); client.closeAfterWrite=true;
                }
                if (client.output.size()>limits.maxOutputBytes) retire.push_back(id);
                else if (client.output.empty() && client.inFlight==0 && !client.pending &&
                         (client.closeAfterWrite || (client.readClosed && client.input.empty()))) retire.push_back(id);
            }
            for (auto id:retire) disconnect(id);
            std::vector<pollfd> fds{{listener,POLLIN,0},{wake[0],POLLIN,0}};
            std::vector<std::uint64_t> ids;
            for (const auto& [id,client]:clients) {
                short events=0;
                if (!client.readClosed && !client.closeAfterWrite && !requests.full() && client.input.size()<maxInput) events|=POLLIN;
                if (!client.output.empty()) events|=POLLOUT;
                fds.push_back({client.fd,events,0}); ids.push_back(id);
            }
            const auto ready=poll(fds.data(),fds.size(),10);
            if (ready<0) { if (errno==EINTR) continue; throw std::runtime_error("poll failed"); }
            if (fds[1].revents&POLLIN) { char bytes[256]; while (read(wake[0],bytes,sizeof(bytes))>0) {} }
            if (fds[0].revents&POLLIN) for (std::size_t accepted=0; accepted<perTurn; ++accepted) {
                const auto fd=accept(listener,nullptr,nullptr);
                if (fd<0) { if (errno==EINTR) continue; if (errno==EAGAIN || errno==EWOULDBLOCK) break; throw std::runtime_error("accept failed"); }
                if (clients.size()==limits.maxClients) { close(fd); continue; }
                nonblocking(fd); setsockopt(fd,IPPROTO_TCP,TCP_NODELAY,&yes,sizeof(yes));
                const auto id=nextPeer++;
                clients.emplace(id,Client{fd,std::make_shared<Peer>(id),{},{},std::nullopt,0,false,false});
            }
            for (std::size_t i=0;i<ids.size();++i) {
                const auto id=ids[i]; auto found=clients.find(id); if (found==clients.end()) continue;
                auto& client=found->second; const auto events=fds[i+2].revents;
                if (events&(POLLERR|POLLNVAL)) { disconnect(id); continue; }
                bool failed=false;
                if ((events&(POLLIN|POLLHUP)) && !client.readClosed && !client.closeAfterWrite) {
                    char bytes[4096];
                    for (std::size_t reads=0;reads<perTurn && client.input.size()<maxInput;++reads) {
                        const auto count=recv(client.fd,bytes,std::min(sizeof(bytes),maxInput-client.input.size()),0);
                        if (count>0) client.input.append(bytes,static_cast<std::size_t>(count));
                        else if (!count) { client.readClosed=true; break; }
                        else if (errno==EINTR) continue;
                        else if (errno==EAGAIN || errno==EWOULDBLOCK) break;
                        else { failed=true; break; }
                    }
                }
                if (!failed && (events&POLLOUT)) while (!client.output.empty()) {
                    const auto count=send(client.fd,client.output.data(),client.output.size(),0);
                    if (count>0) client.output.erase(0,static_cast<std::size_t>(count));
                    else if (count<0 && errno==EINTR) continue;
                    else if (count<0 && (errno==EAGAIN || errno==EWOULDBLOCK)) break;
                    else { failed=true; break; }
                }
                if (failed) disconnect(id);
            }
        }
    } catch (...) { cleanup(); throw; }
    cleanup();
}
}
