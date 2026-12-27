// SPDX-License-Identifier: GPL-3.0-or-later
// Check the draw list -> byte-address buffer handoff separately from WARP.
#include "core/canvas_mask_packet.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <limits>
using namespace shvi;
using canvas_mask::Packet;
using Kind=draw::Item::Kind;
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"mask_packet:%d %s\n",__LINE__,#x);std::exit(1);}}while(0)
static draw::Item grid(uint32_t w,uint32_t h,uint8_t alpha){
    draw::Item it;
    it.kind=Kind::MaskPush;
    it.w=float(w);it.h=float(h);
    it.mask=std::make_shared<const std::vector<uint8_t>>(size_t(w)*h,alpha);
    return it;
}
int main(){
    auto parent=grid(3,2,127),child=grid(1,1,19);
    draw::Item pop,invalid;
    pop.kind=Kind::MaskPop;invalid.kind=Kind::MaskPush;
    const draw::Frame frame{parent,invalid,pop,child,pop,pop};
    const auto required=Packet::required(frame);
    CHECK(required==44);
    std::array<uint8_t,48> data{};
    data.fill(0xef);
    auto word=[&](size_t pos){
        uint32_t v=0;
        std::memcpy(&v,data.data()+pos,4);
        return v;
    };
    Packet p;
    p.attach(data.data(),required);
    p.push(parent);
    CHECK(p.head()==0&&word(0)==Packet::none&&word(4)==3&&word(8)==2&&word(12)==0);
    CHECK(data[16]==127&&data[21]==127&&data[22]==0&&data[23]==0);
    p.push(invalid);p.pop();
    CHECK(p.head()==0&&p.written()==24);
    p.push(child);
    CHECK(p.head()==24&&word(24)==0&&word(28)==1&&word(32)==1&&word(36)==0&&word(40)==19);
    p.push(child);
    CHECK(p.head()==Packet::blocked&&word(44)==0xefefefefu);
    p.pop();CHECK(p.head()==24);
    p.pop();CHECK(p.head()==0);
    p.pop();p.pop();CHECK(p.head()==Packet::none&&p.written()==required);
    Packet cold;
    cold.push(invalid);CHECK(cold.head()==Packet::none);
    cold.push(parent);CHECK(cold.head()==Packet::blocked);
    cold.pop();cold.pop();CHECK(cold.head()==Packet::none);
    auto bad=child;
    bad.h=std::numeric_limits<float>::quiet_NaN();
    p.push(bad);CHECK(p.head()==Packet::blocked);p.pop();
    bad.h=2;p.push(bad);CHECK(p.head()==Packet::blocked);p.pop();
    std::array<uint8_t,340> nested{};
    Packet deep;deep.attach(nested.data(),uint32_t(nested.size()));
    for(uint32_t i=0;i<16;++i){
        deep.push(child);CHECK(deep.head()==20*i);
    }
    deep.push(child);CHECK(deep.head()==Packet::blocked&&deep.written()==320);
    deep.pop();CHECK(deep.head()==300);
    for(int i=0;i<16;++i)deep.pop();
    CHECK(deep.head()==Packet::none);
    draw::Frame heavy(16,grid(512,512,250));
    CHECK(Packet::required(heavy)==4u*1024u*1024u+256);
    heavy.push_back(child);CHECK(Packet::required(heavy)==0);
    std::puts("PASS mask packet: aligned bytes, parent zero, balance, cold, capacity, depth and frame budget");
}
