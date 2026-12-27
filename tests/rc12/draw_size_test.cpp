// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../src/core/overlay_size.h"
#include <thread>
#include <cstdio>
#include <cstdlib>
#define CHECK(v) do{if(!(v)){std::fprintf(stderr,"draw_size:%d %s\n",__LINE__,#v);std::abort();}}while(false)
using namespace shvi::overlay;
int main(){
    detail::DrawSizeState state;
    CHECK(state.get(100)==DrawSize{});
    state.publish(1280,720,101);
    const auto first=state.get(102);
    CHECK(first.width==1280&&first.height==720);
    state.publish(1280,720,120);CHECK(state.get(2119)==first);
    CHECK(state.get(2120)==DrawSize{});
    state.publish(1280,720,2121);CHECK(state.get(2121).generation!=first.generation);
    const auto restored=state.get(2121);
    state.clear();CHECK(state.get(2122)==DrawSize{});
    state.publish(1280,720,2123);CHECK(state.get(2123)!=restored);
    state.publish(20000,100,2124);CHECK(state.get(2125)==DrawSize{});
    state.publish(0,100,2125);CHECK(state.get(2126)==DrawSize{});
    std::atomic<bool> start{};
    std::thread writer([&]{
        while(!start.load())std::this_thread::yield();
        for(unsigned i=0;i<50000;++i){
            state.publish(3840,2160,3000);
            state.clear();
            state.publish(1280,720,3000);
        }
    });
    start.store(true);
    for(unsigned i=0;i<150000;++i){
        const auto v=state.get(3000);
        CHECK(v==DrawSize{}||(v.width==3840&&v.height==2160)||(v.width==1280&&v.height==720));
    }
    writer.join();
    CHECK(state.get(3000).height==720);
    std::puts("PASS draw size: attached, resize generation, expiry and 150000 coherent lock-free reads");
    return 0;
}
