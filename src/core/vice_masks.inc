// SPDX-License-Identifier: GPL-3.0-or-later
// Public ViceHook drawing ABI, independent renderer. Never retain caller memory.
namespace vice_masks {
// Cap the grids retained across drafts, committed layers, workers and old
// Present snapshots together. Reusing a shared layer does not recopy data.
static constexpr size_t maxRetained=64u*1024u*1024u;
static constinit std::atomic<size_t> retained{};
struct Grid {
    explicit Grid(size_t n):bytes(n){}
    ~Grid(){retained.fetch_sub(bytes.size(),std::memory_order_relaxed);}
    Grid(const Grid&)=delete;
    Grid& operator=(const Grid&)=delete;
    std::vector<uint8_t> bytes;
};
static std::shared_ptr<Grid> allocate(size_t n) noexcept {
    auto used=retained.load(std::memory_order_relaxed);
    do{
        if(n>maxRetained-used)return {};
    }while(!retained.compare_exchange_weak(used,used+n,std::memory_order_relaxed));
    try{return std::make_shared<Grid>(n);}
    catch(...){retained.fetch_sub(n,std::memory_order_relaxed);return {};}
}
static bool copy(uint8_t* out,const uint8_t* input,size_t n) noexcept {
    __try{std::memcpy(out,input,n);}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    return true;
}
// An early capacity check avoids copying a rejected 256 KiB grid. The final
// decision is made in Store, including if publication raced a worker copy.
static bool room(void* owner,size_t n){
    if(vice_layers::local.ticket||CanDispatch())
        return (!vice_layers::local.ticket||vice_layers::local.owner==owner)&&draw::List().MaskRoom(n);
    std::lock_guard lock(vice_layers::mu);
    auto* w=vice_layers::group(owner);
    return w&&w->list.MaskRoom(n);
}
static void begin(void* owner,const uint8_t* alpha,int width,int height){
    if(!owner||!vice_layers::enabled())return;
    draw::Item item;
    item.kind=draw::Item::Kind::MaskPush;
    if(alpha&&width>0&&height>0&&width<=512&&height<=512){
        const auto n=size_t(width)*size_t(height);
        auto grid=room(owner,n)?allocate(n):nullptr;
        if(!grid)item.scale=-1; // resource refusal: suppress until matching end
        else if(copy(grid->bytes.data(),alpha,n)){
            item.w=float(width);item.h=float(height);
            item.mask={grid,&grid->bytes};
        }
    }
    // Invalid dimensions or an unreadable pointer enqueue a no-op marker.
    vice_layers::post(owner,std::move(item));
}
}
SHVIX void shviViceBeginMask(const uint8_t* alpha,int w,int h) try{
    vice_masks::begin(canvasOwner(_ReturnAddress()),alpha,w,h);
}catch(...){}
SHVIX void shviViceEndMask() try{
    draw::Item item;item.kind=draw::Item::Kind::MaskPop;
    vice_layers::post(canvasOwner(_ReturnAddress()),std::move(item));
}catch(...){}
