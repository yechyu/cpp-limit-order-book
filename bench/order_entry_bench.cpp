#include <algorithm>
#include <arpa/inet.h>
#include <atomic>
#include <charconv>
#include <chrono>
#include <csignal>
#include <iostream>
#include <mutex>
#include <netinet/tcp.h>
#include <sstream>
#include <stdexcept>
#include <string>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#include <vector>
using Clock=std::chrono::steady_clock;
struct Socket {
    int fd=-1;std::string buffer;
    ~Socket(){if(fd>=0)close(fd);}
    void sendLine(const std::string& line) {
        const auto bytes=line+'\n';std::size_t offset=0;
        while(offset<bytes.size()) {
            auto n=send(fd,bytes.data()+offset,bytes.size()-offset,0);
            if(n<0 && errno==EINTR)continue;
            if(n<=0)throw std::runtime_error("send failed");offset+=static_cast<std::size_t>(n);
        }
    }
    std::string readLine() {
        while(true) {
            auto end=buffer.find('\n');
            if(end!=std::string::npos){auto line=buffer.substr(0,end);buffer.erase(0,end+1);return line;}
            char bytes[4096];auto n=recv(fd,bytes,sizeof(bytes),0);
            if(n<0 && errno==EINTR)continue;
            if(n<=0)throw std::runtime_error("response ended early");buffer.append(bytes,static_cast<std::size_t>(n));
            if(buffer.size()>65536)throw std::runtime_error("response too large");
        }
    }
};
double quantile(std::vector<double> values,unsigned p){std::sort(values.begin(),values.end());return values[(values.size()*p+99)/100-1];}
int main(int argc,char**argv){
    if(argc!=5){std::cerr<<"Usage: order_entry_bench IPv4 port total_requests clients\n";return 1;}
    unsigned port=0;std::size_t total=0,workers=0;
    auto parse=[](const char*text,auto&value){std::string s=text;auto p=std::from_chars(s.data(),s.data()+s.size(),value);return p.ec==std::errc{}&&p.ptr==s.data()+s.size();};
    if(!parse(argv[2],port)||port>65535||!port||!parse(argv[3],total)||!parse(argv[4],workers)||!workers||workers>64||total<workers||total>10000000)return 1;
    std::signal(SIGPIPE,SIG_IGN);
    std::atomic<std::size_t>ready=0;std::atomic<bool>start=false,failed=false;
    std::vector<std::vector<double>>rtts(workers),serverNs(workers);std::vector<std::thread>threads;
    std::mutex errors;
    for(std::size_t w=0;w<workers;++w)threads.emplace_back([&,w]{
        bool announced=false;
        try{
            Socket connection;connection.fd=socket(AF_INET,SOCK_STREAM,0);
            if(connection.fd<0)throw std::runtime_error("socket failed");
            timeval timeout{10,0};setsockopt(connection.fd,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout));setsockopt(connection.fd,SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof(timeout));
            int yes=1;setsockopt(connection.fd,IPPROTO_TCP,TCP_NODELAY,&yes,sizeof(yes));
            sockaddr_in target{};target.sin_family=AF_INET;target.sin_port=htons(port);
            if(inet_pton(AF_INET,argv[1],&target.sin_addr)!=1||connect(connection.fd,reinterpret_cast<sockaddr*>(&target),sizeof(target))<0)throw std::runtime_error("connect failed");
            connection.sendLine("HELLO bench"+std::to_string(w)+" 0");
            if(connection.readLine().rfind("WELCOME",0)!=0)throw std::runtime_error("handshake failed");
            std::uint64_t lastExecution=0;
            const auto one=[&](std::uint64_t seq,bool sample){
                const auto cycle=(seq-1)/4+1;std::string command="REQ "+std::to_string(seq);
                switch((seq-1)%4){
                    case 0:command+=" L "+std::to_string(cycle)+" B 10000 1";break;
                    case 1:command+=" M "+std::to_string(cycle+100000000)+" S 1";break;
                    case 2:command+=" C "+std::to_string(cycle);break;
                    default:command+=" Q "+std::to_string(cycle);break;
                }
                const auto begin=Clock::now();connection.sendLine(command);auto line=connection.readLine();const auto end=Clock::now();
                std::istringstream input(line);std::string tag,code;std::uint64_t returned=0,execution=0,id=0,filled=0,remaining=0,trades=0,latency=0;
                if(!(input>>tag>>returned>>execution>>code>>id>>filled>>remaining>>trades>>latency)||tag!="R"||returned!=seq||execution<=lastExecution||
                    (code!="ACCEPTED"&&code!="CANCELLED"&&code!="NOT_FOUND"&&code!="OPEN"))throw std::runtime_error("invalid execution response");
                lastExecution=execution;
                if(sample){rtts[w].push_back(std::chrono::duration<double,std::micro>(end-begin).count());serverNs[w].push_back(static_cast<double>(latency));}
            };
            for(std::uint64_t seq=1;seq<=1000;++seq)one(seq,false);
            ++ready;announced=true;while(!start.load())std::this_thread::yield();
            const auto count=total/workers+(w<total%workers?1:0);
            for(std::uint64_t seq=1001;seq<=1000+count;++seq)one(seq,true);
        }catch(const std::exception&e){failed=true;std::lock_guard lock(errors);std::cerr<<e.what()<<'\n';if(!announced)++ready;}
    });
    while(ready.load()<workers)std::this_thread::yield();const auto begin=Clock::now();start=true;
    for(auto&thread:threads)thread.join();const auto elapsed=std::chrono::duration<double>(Clock::now()-begin).count();
    if(failed)return 1;
    std::vector<double>rtt,server;
    for(std::size_t w=0;w<workers;++w){rtt.insert(rtt.end(),rtts[w].begin(),rtts[w].end());server.insert(server.end(),serverNs[w].begin(),serverNs[w].end());}
    std::cout<<"clients,requests,seconds,throughput,rtt_p50_us,rtt_p95_us,rtt_p99_us,admission_to_result_p99_ns,failures\n"
        <<workers<<','<<rtt.size()<<','<<elapsed<<','<<rtt.size()/elapsed<<','<<quantile(rtt,50)<<','<<quantile(rtt,95)<<','<<quantile(rtt,99)<<','<<quantile(server,99)<<",0\n";
}
