#include "bounded_queue.hpp"
#include <future>
#include <iostream>
#include <stdexcept>
#include <thread>
void check(bool value) { if (!value) throw std::runtime_error("bounded queue invariant failed"); }
int main() {
    lob::BoundedQueue<int> q(2);
    check(q.tryPush(1));check(q.tryPush(2));check(!q.tryPush(3));
    check(q.tryPop()==1);check(q.tryPop()==2);check(!q.tryPop());
    std::thread producer([&]{for (int i=0;i<10000;++i) check(q.waitPush(i));q.close();});
    int expected=0;while(auto value=q.waitPop()) check(*value==expected++);
    producer.join();check(expected==10000);check(!q.tryPush(1));
    lob::BoundedQueue<int> full(1);check(full.tryPush(1));
    auto blocked=std::async(std::launch::async,[&]{return full.waitPush(2);});
    full.close();check(!blocked.get());
    std::cout<<"Bounded queue FIFO, capacity and shutdown checks passed\n";
}
