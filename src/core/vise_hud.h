// SPDX-License-Identifier: GPL-3.0-or-later
// VISE HUD suffix. The registry is serialized by the overlay lock. Only the
// active Present thread has a borrow, and only that thread touches GPU views.
#pragma once
#include <shvi/vise_draw.h>
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

namespace shvi::overlay::vise_hud {
using Owner=std::uintptr_t;
using Pixels=std::vector<uint8_t>;
struct Picture {
    Owner owner;
    uint32_t width,height;
    std::shared_ptr<const Pixels> bytes;
};
// The caller's memory is borrowed. Copy complete rows only, with no trailing
// padding requirement on the last row. Do not publish a partial update.
inline bool copyRows(uint8_t* dst,const uint8_t* src,size_t row,size_t step,uint32_t height) noexcept {
    __try {
        for(uint32_t y=0;y<height;++y)std::memcpy(dst+row*y,src+step*y,row);
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
}
class Images {
    std::unordered_map<uint32_t,Picture> images;
    uint32_t serial{};
    size_t total{};
public:
    static constexpr size_t ownerLimit=size_t(64)<<20;
    uint32_t create(Owner owner,uint32_t w,uint32_t h,size_t& budget) {
        if(!owner || !w || w>4096 || !h || h>4096 || serial==UINT32_MAX || images.size()>=256)return 0;
        const size_t count=size_t(w)*h*4;
        if(count>budget || total+count>2*ownerLimit)return 0;
        size_t held=0,items=0;
        for(const auto& entry:images)if(entry.second.owner==owner){
            held+=entry.second.bytes->size();
            ++items;
        }
        if(items>=64 || held+count>ownerLimit)return 0;
        images.emplace(serial+1,Picture{owner,w,h,std::make_shared<Pixels>(count)});
        budget-=count;total+=count;
        return ++serial;
    }
    const Picture* find(Owner owner,uint32_t id) const {
        const auto it=images.find(id);
        return it!=images.end() && it->second.owner==owner ? &it->second : nullptr;
    }
    bool update(Owner owner,uint32_t id,const uint8_t* rgba,size_t len,uint32_t stride,size_t& budget) {
        auto it=images.find(id);
        if(!rgba || it==images.end() || it->second.owner!=owner)return false;
        auto& item=it->second;
        const size_t row=size_t(item.width)*4, step=stride?stride:row, count=item.bytes->size();
        const uint64_t need=uint64_t(step)*(item.height-1)+row;
        if(step<row || need>len || need>UINTPTR_MAX-reinterpret_cast<uintptr_t>(rgba) || count>budget)return false;
        budget-=count;
        auto px=std::make_shared<Pixels>(count);
        if(!copyRows(px->data(),rgba,row,step,item.height))return false;
        item.bytes=std::move(px);
        return true;
    }
    void destroy(Owner owner,uint32_t id) {
        if(const auto* p=find(owner,id)){total-=p->bytes->size();images.erase(id);}
    }
    void drop(Owner owner) {
        std::erase_if(images,[&](const auto& entry){
            if(entry.second.owner!=owner)return false;
            total-=entry.second.bytes->size();
            return true;
        });
    }
};

// A draw pins the exact image revision in the allocator's fence batch. The
// cache owns current revisions only. Replacing/destroying the CPU image or
// unregistering the plugin cannot update an SRV in a submitted command list.
template<class Texture> struct Uploads {
    using Batch=std::vector<std::shared_ptr<Texture>>;
    struct Entry {std::weak_ptr<const Pixels> pixels;std::shared_ptr<Texture> texture;};
    std::vector<Entry> cache;
    void reap(){std::erase_if(cache,[](const Entry& e){return e.pixels.expired();});}
    template<class Make>
    Texture* pin(const Picture& pic,Batch& batch,Make make){
        for(auto& e:cache)if(e.pixels.lock()==pic.bytes){
            if(std::find(batch.begin(),batch.end(),e.texture)==batch.end())batch.push_back(e.texture);
            return e.texture.get();
        }
        // All allocations for ownership precede recording the copy.
        if(batch.size()==batch.capacity())batch.reserve(batch.size()*2+1);
        if(cache.size()==cache.capacity())cache.reserve(cache.size()*2+1);
        auto texture=make(pic);
        if(!texture)return nullptr;
        batch.push_back(texture);
        cache.push_back({pic.bytes,std::move(texture)});
        return batch.back().get();
    }
};

struct Color {float r,g,b,a;};
inline bool valid(Color c){
    return std::isfinite(c.r)&&std::isfinite(c.g)&&std::isfinite(c.b)&&std::isfinite(c.a);
}
inline bool coord(float x){return std::isfinite(x) && std::abs(x)<=1048576.f;}
inline bool box(float x,float y,float w,float h){
    return coord(x)&&coord(y)&&coord(w)&&coord(h)&&w>0.f&&h>0.f;
}
template<class Backend> struct Borrow {
    Backend out;
    Images& images;
    Owner owner;
    void* token;
    shvi_vise_draw_v1* table{};
    unsigned operations=4096,depth{},suppressed{};
    size_t bytes=32768,copyBudget=2*Images::ownerLimit;
    inline static thread_local Borrow* current{};
    static Borrow* get(void* ctx,bool drawing=true) {
        auto* f=current;
        if(!f || !ctx || ctx!=f->token || !f->owner || !f->operations)return nullptr;
        --f->operations;
        return drawing && f->suppressed ? nullptr : f;
    }
    void finish(){
        while(depth){out.pop();--depth;}
        suppressed=0;
        token=nullptr;
        if(table)table->ctx=nullptr;
    }
    static void rotate(const shvi_vise_draw_v1* draw,std::uintptr_t& serial){
        auto* f=current;
        if(!f || !draw || f->table!=draw)return;
        f->finish();
        if(f->owner && serial!=UINTPTR_MAX)
            f->table->ctx=f->token=reinterpret_cast<void*>(++serial);
    }
    static void VISE_CALL push(void* ctx,float x,float y,float w,float h){
        auto* f=get(ctx,false);
        if(!f)return;
        // Never draw unclipped in a refused nested scope, or allow its pop
        // to remove the parent (including the host's own base clip).
        if(f->suppressed || f->depth>=16 || !box(x,y,w,h)){++f->suppressed;return;}
        f->out.push(x,y,w,h);
        ++f->depth;
    }
    static void VISE_CALL pop(void* ctx){
        if(auto* f=get(ctx,false)){
            if(f->suppressed)--f->suppressed;
            else if(f->depth){f->out.pop();--f->depth;}
        }
    }
    static void VISE_CALL gradient(void* ctx,float x,float y,float w,float h,
            float r0,float g0,float b0,float a0,float r1,float g1,float b1,float a1,int32_t direction){
        auto* f=get(ctx);
        const Color start{r0,g0,b0,a0},end{r1,g1,b1,a1};
        if(!f || !box(x,y,w,h) || !valid(start) || !valid(end) || (a0<=0.f&&a1<=0.f))return;
        f->out.gradient(x,y,w,h,start,end,direction==1);
    }
    bool textOk(vise_str_view_t text,float px){
        if(!(px>0.f && px<=128.f) || !text.data || !text.len || text.len>4096 || text.len>bytes)return false;
        bytes-=text.len;
        return !std::memchr(text.data,0,text.len) &&
               MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data,int(text.len),nullptr,0)>0;
    }
    static int weight(int32_t w){return w==1 || w==2?w:0;}
    static void VISE_CALL text(void* ctx,float x,float y,vise_str_view_t s,float px,int32_t face,
                                float r,float g,float b,float a,int32_t align){
        auto* f=get(ctx);
        const Color ink{r,g,b,a};
        if(!f || !coord(x) || !coord(y) || !valid(ink) || a<=0 || align<0 || align>2 || !f->textOk(s,px))return;
        f->out.text(x,y,s,px,weight(face),ink,align);
    }
    static void VISE_CALL measure(void* ctx,vise_str_view_t s,float px,int32_t face,float* width,float* height){
        auto* f=get(ctx,false);
        float w=0,h=0;
        if(f && f->textOk(s,px))f->out.measure(s,px,weight(face),w,h);
        if(width)*width=w;
        if(height)*height=h;
    }
    static uint32_t VISE_CALL create(void* ctx,uint32_t w,uint32_t h) try {
        auto* f=get(ctx,false);
        return f?f->images.create(f->owner,w,h,f->copyBudget):0;
    } catch(...){return 0;}
    static int32_t VISE_CALL update(void* ctx,uint32_t id,const uint8_t* rgba,size_t size,uint32_t stride) try {
        auto* f=get(ctx,false);
        return f && f->images.update(f->owner,id,rgba,size,stride,f->copyBudget);
    } catch(...){return 0;}
    static int32_t VISE_CALL draw(void* ctx,uint32_t id,float x,float y,float w,float h,
                                  float r,float g,float b,float a) try {
        auto* f=get(ctx);
        const Color tint{r,g,b,a};
        if(!f || !box(x,y,w,h) || !valid(tint) || a<=0.f)return 0;
        const auto* pic=f->images.find(f->owner,id);
        return pic && f->out.image(*pic,x,y,w,h,tint);
    } catch(...){return 0;}
    static void VISE_CALL destroy(void* ctx,uint32_t id){
        if(auto* f=get(ctx,false))f->images.destroy(f->owner,id);
    }
    static shvi_vise_draw_ext_v1 api(shvi_vise_draw_v1 base){
        base.size=SHVI_VISE_DRAW_1_10_SIZE;
        return {base,text,measure,gradient,push,pop,create,update,draw,destroy};
    }
};
} // namespace shvi::overlay::vise_hud
