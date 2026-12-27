// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the actual VISE borrow and texture retirement policy without a
// game, GPU or third-party plugin. The official header supplies the ABI.
#include "reference/vise-1.10/vise.h"
#include "core/vise_hud.h"
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <thread>
#include <type_traits>

namespace h=shvi::overlay::vise_hud;
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"hud_vise:%d %s\n",__LINE__,#x);std::exit(1);}}while(false)
#define SLOT(t,m) static_assert(offsetof(t,m)==offsetof(vise_draw_api_v1,m) && \
                                std::is_same_v<decltype(t::m),decltype(vise_draw_api_v1::m)>)
#define OLD(m) SLOT(shvi_vise_draw_v1,m)
#define NEW(m) SLOT(shvi_vise_draw_ext_v1,m)
OLD(size); OLD(ctx); OLD(viewport_width); OLD(viewport_height);
OLD(draw_rect); OLD(draw_rect_outline); OLD(draw_line); OLD(draw_text); OLD(measure_text);
NEW(draw_text_px); NEW(measure_text_px); NEW(draw_rect_gradient);
NEW(push_clip_rect); NEW(pop_clip_rect);
NEW(create_canvas); NEW(update_canvas); NEW(draw_canvas); NEW(destroy_canvas);
static_assert(sizeof(shvi_vise_draw_v1)==offsetof(vise_draw_api_v1,draw_text_px));
static_assert(SHVI_VISE_DRAW_1_8_SIZE==offsetof(vise_draw_api_v1,draw_rect_gradient));
static_assert(SHVI_VISE_DRAW_1_10_SIZE==sizeof(vise_draw_api_v1));
static_assert(alignof(shvi_vise_draw_ext_v1)==alignof(vise_draw_api_v1));
#undef NEW
#undef OLD
#undef SLOT

struct Texture {h::Pixels pixels;};
using Store=h::Uploads<Texture>;
struct Sink {
    Store store;
    Store::Batch first,second;
    bool next{},deny{},vertical{};
    int depth{},draws{},weight{},anchor{},gradients{},uploads{};
    void push(float,float,float,float){++depth;}
    void pop(){CHECK(depth>0);--depth;}
    void text(float,float,vise_str_view_t,float,int face,h::Color,int32_t align){
        weight=face;anchor=align;++draws;
    }
    void measure(vise_str_view_t,float px,int face,float& w,float& v){
        weight=face;w=px*2;v=px;
    }
    void gradient(float,float,float,float,h::Color a,h::Color b,bool top){
        CHECK(a.r==1 && b.b==1);vertical=top;++gradients;
    }
    bool image(const h::Picture& p,float,float,float,float,h::Color tint){
        CHECK(tint.a==.5f);
        return store.pin(p,next?second:first,[this](const h::Picture& pic){
            if(deny)return std::shared_ptr<Texture>{};
            ++uploads;
            return std::make_shared<Texture>(*pic.bytes);
        })!=nullptr;
    }
};
using Frame=h::Borrow<Sink>;

int main(){
    h::Images images;
    std::uintptr_t seq=10;
    Frame frame{{},images,1,reinterpret_cast<void*>(seq)};
    auto& out=frame.out;
    shvi_vise_draw_v1 base{};
    base.ctx=frame.token;
    auto wire=Frame::api(base);
    frame.table=&wire.base;
    Frame::current=&frame;
    vise_draw_api_v1 api{};
    std::memcpy(&api,&wire,sizeof(api));
    auto* ctx=api.ctx;
    CHECK(api.size==sizeof(api) && ctx==frame.token);
    const vise_str_view_t text{"\xe5\xad\x97",3};
    float width{},height{};
    api.measure_text_px(ctx,text,18.5f,VISE_TEXT_WEIGHT_SEMIBOLD,&width,&height);
    CHECK(width==37 && height==18.5f && out.weight==1);
    api.draw_text_px(ctx,10,0,text,.5f,VISE_TEXT_WEIGHT_BOLD,1,1,1,1,VISE_TEXT_ALIGN_RIGHT);
    CHECK(out.draws==1 && out.weight==2 && out.anchor==2);
    api.draw_text_px(ctx,0,0,text,20,42,1,1,1,1,VISE_TEXT_ALIGN_CENTER);
    CHECK(out.draws==2 && out.weight==0 && out.anchor==1);
    for(float f:{0.f,-1.f,std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()}){
        api.measure_text_px(ctx,text,f,0,&width,&height);
        CHECK(!width && !height);
        api.draw_text_px(ctx,0,0,text,f,0,1,1,1,1,0);
    }
    api.draw_text_px(ctx,0,0,{"\xc0",1},12,0,1,1,1,1,0);
    api.draw_text_px(ctx,0,0,{"x\0y",3},12,0,1,1,1,1,0);
    CHECK(out.draws==2);
    auto grad=[&](int d){api.draw_rect_gradient(ctx,0,0,10,20,1,0,0,1,0,0,1,1,d);};
    grad(VISE_GRADIENT_HORIZONTAL);CHECK(!out.vertical && out.gradients==1);
    for(int i=0;i<17;++i)api.push_clip_rect(ctx,1,2,3,4);
    grad(1);CHECK(out.depth==16 && out.gradients==1);
    api.pop_clip_rect(ctx);grad(VISE_GRADIENT_VERTICAL);
    CHECK(out.depth==16 && out.gradients==2 && out.vertical);
    for(int i=0;i<17;++i)api.pop_clip_rect(ctx);
    CHECK(!out.depth);
    api.push_clip_rect(ctx,1,2,0,4);grad(0);api.pop_clip_rect(ctx);
    CHECK(out.gradients==2 && !out.depth);
    CHECK(!api.create_canvas(ctx,0,1) && !api.create_canvas(ctx,4097,4096));
    const auto id=api.create_canvas(ctx,2,2);
    CHECK(id && *images.find(1,id)->bytes==h::Pixels(16));
    uint8_t test[]{1,2,3,4,5,6,7,8,99,99,99,99,9,10,11,12,13,14,15,16};
    CHECK(!api.update_canvas(ctx,id,test,19,12));
    CHECK(!api.update_canvas(ctx,id,test,20,7));
    CHECK(!api.update_canvas(ctx,id,nullptr,20,12));
    CHECK(!api.update_canvas(ctx,id,test,20,UINT32_MAX));
    CHECK(*images.find(1,id)->bytes==h::Pixels(16));
    CHECK(api.update_canvas(ctx,id,test,20,12));
    std::fill(std::begin(test),std::end(test),uint8_t(80));
    auto draw=[&](void* token){return api.draw_canvas(token,id,10,20,16,16,1,1,1,.5f);};
    CHECK(!api.draw_canvas(ctx,id,10,20,16,16,1,1,1,0) && out.first.empty());
    out.deny=true;
    CHECK(!draw(ctx) && out.first.empty() && out.store.cache.empty());
    out.deny=false;
    CHECK(draw(ctx) && draw(ctx) && out.first.size()==1 && out.uploads==1);
    for(size_t i=0;i<16;++i)CHECK(out.first[0]->pixels[i]==i+1);
    std::thread wrong([&]{
        CHECK(!draw(ctx) && !api.create_canvas(ctx,1,1));
        CHECK(!api.update_canvas(ctx,id,test,16,0));
        api.destroy_canvas(ctx,id);
        float w=1,v=1;
        api.measure_text_px(ctx,text,12,0,&w,&v);
        CHECK(!w && !v);
        Frame::rotate(&wire.base,seq);
    });
    wrong.join();
    CHECK(seq==10 && frame.token==ctx && images.find(1,id));
    api.push_clip_rect(ctx,0,0,1,1);
    Frame::rotate(&base,seq);
    CHECK(out.depth==1);
    Frame::rotate(&wire.base,seq);
    CHECK(!out.depth && !draw(ctx) && wire.base.ctx!=ctx);
    ctx=wire.base.ctx;
    out.next=true;
    CHECK(draw(ctx) && out.second.size()==1 && out.uploads==1);
    CHECK(api.update_canvas(ctx,id,test,16,0) && draw(ctx));
    CHECK(out.second.size()==2 && out.uploads==2);
    CHECK(out.first[0]->pixels[0]==1 && out.second[1]->pixels[0]==80);
    std::weak_ptr<Texture> old=out.first[0],latest=out.second[1];
    frame.owner=2;
    CHECK(!draw(ctx) && !api.update_canvas(ctx,id,test,16,0));
    api.destroy_canvas(ctx,id);
    CHECK(images.find(1,id));
    frame.owner=1;
    api.destroy_canvas(ctx,id);
    CHECK(!draw(ctx) && !images.find(1,id));
    out.store.reap();
    CHECK(out.store.cache.empty() && !old.expired() && !latest.expired());
    out.first.clear();CHECK(!old.expired());
    out.second.clear();CHECK(old.expired() && latest.expired());
    const auto next=api.create_canvas(ctx,1,1);
    CHECK(next && next!=id);
    for(int i=1;i<64;++i)CHECK(api.create_canvas(ctx,1,1));
    CHECK(!api.create_canvas(ctx,1,1));
    images.drop(1);
    CHECK(!images.find(1,next));
    CHECK(api.create_canvas(ctx,1,1));
    frame.operations=1;
    api.push_clip_rect(ctx,1,1,1,1);
    CHECK(out.depth==1 && !api.create_canvas(ctx,1,1));
    frame.finish();
    CHECK(!out.depth && !wire.base.ctx);
    Frame::current=nullptr;
    CHECK(!api.create_canvas(ctx,1,1));
    std::puts("PASS VISE HUD 1.4/1.8/1.10: 18 ABI fields, text, gradients, clips, TLS, RGBA and two fence batches");
}
