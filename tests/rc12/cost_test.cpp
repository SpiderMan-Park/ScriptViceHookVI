// No real clock delay is needed: bins, rollover and peaks have explicit inputs.
#include "core/plugin_cost.h"
#include "core/callbacks.h"
#include <cassert>
#include <cstdio>
#include <thread>
#include <vector>

namespace shvi::log { void Write(const char*,...){} }
using namespace shvi;
struct Event { CallbackList<>* group; unsigned count{}; };
static void count(void* ptr){
    auto& e=*static_cast<Event*>(ptr);
    ++e.count;
}
static void removeSelf(void* ptr){
    auto& e=*static_cast<Event*>(ptr);
    ++e.count;
    e.group->RemoveOwner(ptr);
}
static void exercise(unsigned n){
    CallbackList<> list;
    Event e{&list};
    auto tick=cost::bind(&e);
    assert(list.Add(&e,removeSelf,&e));
    for(unsigned i=1;i<n;++i)assert(list.Add(&e,count,&e));
    list.Run();
    assert(list.Size()==0 && e.count==n && !list.FaultCount());
    list.Run();
    assert(e.count==n && list.WaitIdle(1));
    assert(tick==cost::bind(&e));
    cost::forget(&e);
    assert(tick!=cost::bind(&e));
    cost::forget(&e);
}
int main(){
    timing::enable(true);
    const auto first=timing::generation();
    timing::Presents samples;
    samples.add(90,95,97);
    samples.add(100,105,106);
    assert(samples.count==1 && samples.span[0]==10);
    timing::enable(false);
    samples.add(200,220,300);
    timing::enable(true);
    samples.add(20000000,20000011,20000014);
    assert(samples.count==0 && samples.paints.gapPeak==0 && samples.paints.samples==1);
    assert(timing::generation()!=first);
    timing::Window check;
    assert(!check.add(1,50,200,20) && check.samples==1 && check.gapPeak==0);
    assert(check.add(1,10000050,8000,2100) && check.peak==8000 && check.slow==1);
    assert(!check.add(3,20000050,10,11000000) && check.peak==10 && !check.gapPeak);
    timing::enable(false);
    cost::Meter meter;
    meter.add(4000);meter.add(2000);
    assert(meter.close(1)==6000);
    assert(!meter.firstSlow());
    cost::Meter slow;
    for(unsigned i=0;i<60;++i){slow.add(7000);slow.close(10*i);}
    assert(slow.firstSlow() && !slow.firstSlow());
    meter.add(1000);meter.close(501);
    meter.close(900);
    auto r=meter.read(1000);
    assert(r.average==7.f/3 && r.high==6.f);
    r=meter.read(1001);assert(r.average==.5f && r.high==6.f);
    r=meter.read(2001);assert(r.average==0.f && r.high==1.f);
    assert(meter.read(2501).high==0);
    cost::Meter wrap;
    wrap.add(11250);wrap.close(UINT32_MAX-10ULL);
    assert(wrap.read(UINT32_MAX+44ULL).high==11.25f);
    for(unsigned i=0;i<4096;++i){wrap.add(1000);wrap.close(UINT32_MAX+100ULL+i);}
    auto final=wrap.read(UINT32_MAX+4200ULL);
    assert(final.average==1.f&&final.high==1.f);
    cost::Meter sameFrame;
    sameFrame.add(3000);sameFrame.close(10,11,20);
    sameFrame.add(3000);assert(sameFrame.close(15,11,20)==6000);
    assert(sameFrame.read(15).high==6.f && sameFrame.read(15).average==6.f);
    sameFrame.add(1200);sameFrame.close(25,12,20); // same number, new epoch
    sameFrame.add(400);sameFrame.close(27);       // no proof, separate samples
    sameFrame.add(400);sameFrame.close(30);
    assert(sameFrame.read(30).average==2.f && sameFrame.read(30).high==6.f);
    cost::Meter parallel;
    std::vector<std::thread> inputs;
    for(int t=0;t<4;++t)inputs.emplace_back([&]{for(unsigned i=0;i<10000;++i)parallel.add(1);});
    for(auto& t:inputs)t.join();
    assert(parallel.close(3)==40000);
    int a=0,b=0;
    auto caller=cost::bind(&a),callee=cost::bind(&b);
    cost::Slice dispatch(caller);
    cost::Slice nested(callee);
    const auto child=nested.finish(),total=dispatch.finish();
    assert(total>=child && dispatch.finish()==0 && caller->close(7)+callee->close(7)==total);
    cost::forget(&a);cost::forget(&b);
    for(const unsigned n:{1,8,9,26})exercise(n);
    std::puts("PASS attribution, nested events, invalidation, 1s mean, 2s peak, rollover, concurrent input, both snapshot sizes.");
}
