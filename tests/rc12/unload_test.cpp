#include "core/vice_unload.h"
#include <cassert>
#include <thread>
static int order;
static void f(){ order=order*10+1; }
static void g(){ order=order*10+2; }
int main(){
    shvi::vice_unload::Handlers a;
    auto yes=[](){return true;};
    int owner1{},owner2{};
    assert(!a.add(&owner1,nullptr,yes));
    assert(!a.add(&owner1,f,[]{return false;}));
    assert(a.add(&owner1,f,yes));
    assert(a.add(&owner2,g,yes));
    assert(a.add(&owner1,g,yes));
    assert(a.any(&owner1)&&a.any(&owner2));
    auto b=a.take(&owner1);
    assert(b.count==2 && !a.any(&owner1));
    assert(a.take(&owner1).count==0 && a.any(&owner2));
    for(size_t i=0;i<b.count;++i)b.calls[i]();
    assert(order==12);
    assert(a.take(&owner2).count==1);
    auto fill=[&](int* p){for(int i=0;i<256;++i)assert(a.add(p,f,yes));};
    std::thread t(fill,&owner2);
    fill(&owner1);t.join();
    assert(!a.add(&owner1,g,yes));
    assert(a.take(&owner1).count==256 && a.take(&owner2).count==256);
    assert(!a.any(&owner1) && !a.any(&owner2));
}
