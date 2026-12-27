// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/vice_values.h"
#include <cassert>
#include <cstdio>
#include <limits>
#include <iterator>
using namespace shvi::vice_values;
static_assert(bucket(0)==0 && bucket(1)==2 && bucket(2)<0 && bucket(3)<0 && bucket(-1)<0);
static_assert(inventoryTask==0x8DD851918FCDCCA4ull);
constexpr auto request=grant(0x1234u,0x9450u,8192u,65535,false);
static_assert(request[0]==0x1234 && request[1]==0x9450 && request[4]==8192);
static_assert(request[5]==0x0000ffff00000001ull && request[6]==0xe4df46d500000000ull);
static_assert(request[7]==0 && request[8]==0 && request.size()==9);
static_assert(grant(1,2,3,1,true)[5]==0xffffffff00000002ull);
static_assert(!received(false,-1,0,true,true) && !received(false,33,33,true,true));
static_assert(received(false,4,5,false,false) && received(false,0,0,false,true));
static_assert(received(true,0,0,true,true) && !received(true,1,1,false,false));
int main(){
    ReturnArea r;
    std::fill(std::begin(r.words),std::end(r.words),0xaa);
    const std::uint64_t four[]{1,2,3,4};
    auto* out=r.assign(four);
    assert(std::uintptr_t(out)%16==0);
    for(unsigned i=0;i<16;++i)assert(out[i]==(i<4?i+1:0));
    Crop crop{};
    assert(region(64,128,64,32,256,256,crop));
    assert(crop.u==.25f && crop.v==.5f && crop.du==.25f && crop.dv==.125f);
    assert(region(0,0,128,64,128,64,crop));
    assert(!region(1,0,128,64,128,64,crop));
    assert(!region(0,0,0,1,1,1,crop));
    assert(!region(0,0,16,std::numeric_limits<float>::quiet_NaN(),16,20,crop));
    std::puts("PASS ABI adapters: account isolation, task cells, 16 aligned result slots, crop bounds.");
}
