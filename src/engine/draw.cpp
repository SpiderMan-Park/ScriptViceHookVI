// GENERIC. See draw.h.
#include "draw.h"

#include <algorithm>
#include <atomic>

namespace shvi::draw {

DrawList::DrawList() : front_(std::make_shared<const Frame>()) {}

bool DrawList::MaskRoom(std::size_t size) const {
    const auto& s=Scope();
    return !s.blocked()&&s.depth<maxScopes&&s.masks<maskLimit&&size<=maskBudget-s.bytes&&
           (Recording()||back_.size()+s.depth+2<=shapeLimit);
}

bool DrawList::ClipState::allow(const Item& it,bool room){
    const bool mask=it.kind==K::MaskPush;
    if(!mask&&it.kind!=K::ClipPush)
        return room&&!blocked()&&(it.kind!=K::ImageAdd||(!masks&&!liveClips));
    const bool valid=mask?bool(it.mask):it.scale>=0;
    const auto size=mask&&valid?it.mask->size():0;
    // A negative scale on a mask denotes a local resource refusal, distinct
    // from a bad caller grid (a harmless, paired marker). Never publish it.
    if(!room||blocked()||depth>=maxScopes||(!mask&&clips>=clipLimit)||
       (mask&&(it.scale<0||(valid&&(masks>=maskLimit||size>maskBudget-bytes))))){
        if(refused<rejected.size()){
            rejected[refused++]=mask;
            if(mask)++refusedMasks;
        }else if(refused!=SIZE_MAX&&rejected[rejected.size()-1]==mask){
            ++refused; // an arbitrarily long tail of identical refusals
            if(mask)++refusedMasks;
        }else refused=SIZE_MAX; // unrepresentable nesting: hide until boundary
        return false;
    }
    open[depth++]={mask,valid};
    if(mask){bytes+=size;if(valid)++masks;}
    else{++clips;if(valid)++liveClips;}
    return true;
}

std::size_t DrawList::ClipState::closing(K kind){
    const bool mask=kind==K::MaskPop;
    if(refused==SIZE_MAX)return 0;
    if(mask?refusedMasks!=0:refusedMasks!=refused){
        // The requested kind exists among rejected opens. Drop down to it.
        if(refused>rejected.size()){
            const bool tail=rejected[rejected.size()-1];
            if(tail==mask){--refused;if(mask)--refusedMasks;return 0;}
            if(tail)refusedMasks-=refused-rejected.size();
            refused=rejected.size();
        }
        while(refused){
            const bool top=rejected[--refused];
            if(top)--refusedMasks;
            if(top==mask)break;
        }
        return 0;
    }
    // An unmatched end leaves both the denied and live stacks untouched.
    for(std::size_t i=depth;i;--i)if(open[i-1].mask==mask){
        refused=refusedMasks=0;
        return depth-i+1;
    }
    return 0;
}

Item::Kind DrawList::ClipState::pop(){
    const auto top=open[--depth];
    if(top.mask){if(top.valid)--masks;return K::MaskPop;}
    --clips;if(top.valid)--liveClips;
    return K::ClipPop;
}

void DrawList::Store(Item&& item,bool bounded){
    using K=Item::Kind;
    const bool record=Recording();
    auto& s=record?recorded_:clips_;
    auto emit=[&](Item&& it){if(record)recorder_(std::move(it));else Push(std::move(it));};
    if(item.kind==K::MaskPop||item.kind==K::ClipPop){
        for(auto n=s.closing(item.kind);n;--n){
            Item pop;pop.kind=s.pop();emit(std::move(pop));
        }
        return;
    }
    // Reserve one close per admitted opener. Recorders reserve their own
    // slots. UI text/rect/image retain their existing independent capacity.
    const bool push=item.kind==K::MaskPush||item.kind==K::ClipPush;
    const bool room=record||(!bounded&&!push)||back_.size()+s.depth+(push?2u:1u)<=shapeLimit;
    if(s.allow(item,room))emit(std::move(item));
}

void DrawList::ResolveScopes(Frame& items){
    using K=Item::Kind;
    ClipState state{};
    std::size_t dst=0;
    // Each source is already balanced (including generated typed pops).
    // Compact in place, charging each instance of a repeated layer.
    for(auto& it:items){
        if(it.kind==K::MaskPop||it.kind==K::ClipPop){
            if(!state.closing(it.kind))continue;
            state.pop();
        }else if(!state.allow(it,true))continue;
        if(&it!=&items[dst])items[dst]=std::move(it);
        ++dst;
    }
    items.resize(dst);
}

void DrawList::AddRect(float x, float y, float w, float h, std::uint32_t rgba) {
    Item it;
    it.kind = Item::Kind::Rect;
    it.x = x, it.y = y, it.w = w, it.h = h;
    it.rgba = rgba;
    Store(std::move(it));
}

void DrawList::AddText(std::string_view text, float x, float y, float scale, std::uint32_t rgba, int align, int font) {
    Item it;
    it.kind = Item::Kind::Text;
    it.x = x, it.y = y;
    it.rgba = rgba;
    it.scale = scale;
    it.align = std::clamp(align, 0, 2);
    it.font = font >= 0 && font < kFontCount ? font : kFontRegular;
    it.text.assign(text);
    Store(std::move(it));
}

void DrawList::AddImage(std::uint32_t texture, float x, float y, float w, float h, std::uint32_t rgba) {
    Item it;
    it.kind = Item::Kind::Image;
    it.x = x, it.y = y, it.w = w, it.h = h;
    it.rgba = rgba;
    it.texture = texture;
    Store(std::move(it));
}

void DrawList::Swap(Frame next) {
    PublishShared(std::make_shared<const Frame>(std::move(next)));
}

void DrawList::PublishShared(std::shared_ptr<const Frame> f) {
    if(!f)return;
    back_.clear();
    clips_={};
    std::shared_ptr<const Frame> old;
    {
        std::lock_guard<std::mutex> lock(mu_);
        old = std::move(front_);
        front_ = std::move(f);
        ++gen_;
    }
    // `old` is released here, outside the lock.
}

void DrawList::CloseClips() {
    // A dispatch boundary is not a new frame. Keep this frame's mask charge.
    clips_.refused=clips_.refusedMasks=0;
    while(clips_.depth){
        Item pop;pop.kind=clips_.pop();
        Push(std::move(pop));
    }
}

void DrawList::Publish() {
    CloseClips();
    Frame next;
    next.swap(back_);
    Swap(std::move(next));
}

void DrawList::Clear() {
    back_.clear();
    Swap(Frame{});
}

std::shared_ptr<const Frame> DrawList::Front() const {
    std::lock_guard<std::mutex> lock(mu_);
    return front_;
}

std::uint64_t DrawList::Generation() const {
    std::lock_guard<std::mutex> lock(mu_);
    return gen_;
}

DrawList& List() {
    static DrawList d;
    return d;
}

void FinishTick(bool pluginsRan) {
    if (pluginsRan) List().Publish();
    else List().Clear();
}

namespace {
std::atomic<Platform*> g_platform{nullptr};
}

void SetPlatform(Platform* p) { g_platform.store(p); }

void Rect(float x, float y, float w, float h, std::uint32_t rgba) { List().AddRect(x, y, w, h, rgba); }

void Text(const char* utf8, float x, float y, float scale, std::int32_t font, std::uint32_t rgba, std::int32_t align) {
    if (!utf8) return;
    List().AddText(std::string_view(utf8), x, y, scale, rgba, align, font);
}

void DisableMenuControls() {
    if (Platform* p = g_platform.load()) p->DisableMenuControls();
}

}  // namespace shvi::draw
