// SPDX-License-Identifier: GPL-3.0-or-later
// Include after vice_hud.inc. ViceHook 0.35 main.h:914-927.
// Opt-in text-only HUD fallback. A local id is a cancellation token, never a game message.
// No phone screen, contacts, input interception, synthetic events or native writes.
namespace vice_cards {
using U=std::uint64_t;
constexpr int firstLocal=0x40000000;
struct Card {
    int id{};
    U epoch{},expires{};
    vice_layers::Layer layer;
};
static std::mutex mutex;
static Card cards[16]{};
static int issued=firstLocal-1;
static std::atomic<bool> enabled{};
static std::atomic<bool> active{};

static void reset(){
    std::lock_guard lock(mutex);
    for(auto& c:cards)c={};
    active=false; // never recycle handles across world changes
}
static void setOverlay(bool on){
    enabled=on;
    if(!on)reset();
}
static void removeOwner(void* owner){
    if(!owner||!active.load())return;
    std::lock_guard lock(mutex);
    for(auto& c:cards)if(c.layer.owner==owner)c={};
}

// Inputs have already passed vice_hud::valid. Split only at code point boundaries.
static std::string wrap(const char* text,int& rows){
    std::string result;
    int col=0;
    rows=1;
    for(const char* p=text;*p;++p){
        const auto c=static_cast<unsigned char>(*p);
        if((c&0xc0)!=0x80){
            const int width=c<128?1:2;
            if(col+width>42){result+='\n';col=0;++rows;}
            col+=width;
        }
        result+=*p;
    }
    return result;
}
static std::shared_ptr<const vice_layers::Batch> build(const char* sender,const char* body){
    // Private immutable layer. Do not touch a caller's open layerBegin recording.
    int titleRows{},bodyRows{};
    const auto title=wrap(sender,titleRows),text=wrap(body,bodyRows);
    const float bodyY=.123f+.019f*float(titleRows);
    const float height=bodyY+.018f*float(bodyRows)+.014f-.065f;
    draw::DrawList list;
    list.AddRect(.635f,.065f,.335f,height,0x10161ff4u);
    list.AddRect(.635f,.065f,.003f,height,0xffbe51ffu);
    list.AddText("HUD",.651f,.078f,.014f/overlay::kTextScale,0xffbe51ffu,0,draw::kFontBold);
    list.AddText(title,.651f,.111f,.019f/overlay::kTextScale,0xffffffffu,0,draw::kFontBold);
    list.AddText(text,.651f,bodyY,.018f/overlay::kTextScale,0xe1e8efffu,0);
    auto batch=std::make_shared<vice_layers::Batch>();
    batch->items=list.BackItems();
    return batch;
}
static bool live(const Card& c,U epoch,U now){
    return c.id && c.epoch==epoch && now<c.expires;
}
static int post(void* site,const char* sender,const char* text,U picture,float seconds,int layer){
    if(!enabled.load()||picture||layer!=0){
        SHVI_LOG("hudTextCard: native phone unavailable; opt-in HUD supports plain text only");
        return 0;
    }
    auto* owner=vice_hud::caller(site);
    if(!owner||!vice_layers::enabled()||!g_pluginsRun.load()||!vice_hud::available()||
       !getFocusEpoch()||!vice_hud::valid(sender)||!vice_hud::valid(text)||
       !(seconds>0.f&&seconds<=60.f))return 0;
    const U epoch=motion_sample::clockState.epoch;
    const auto batch=build(sender,text);
    const U now=GetTickCount64();
    std::lock_guard lock(mutex);
    if(!enabled.load()||!vice_layers::enabled()||!g_pluginsRun.load()||
       g->retiring.load()==owner||epoch!=motion_sample::clockState.epoch||issued==INT_MAX)return 0;
    for(auto& c:cards)if(!live(c,epoch,now)){
        c={++issued,epoch,now+static_cast<U>(std::ceil(seconds*1000.f)),{owner,batch}};
        active=true;
        return c.id;
    }
    return 0;
}
static void clear(void* site,int id){
    if(id<firstLocal||!active.load())return;
    void* owner=vice_hud::caller(site);
    if(!owner)return;
    std::lock_guard lock(mutex);
    for(auto& c:cards)
        if(c.id==id && c.epoch==motion_sample::clockState.epoch && c.layer.owner==owner)c={};
}
// Tick after scripts, immediately before publishing the ordinary HUD layer.
static void tick() noexcept {
    if(!active.load())return;
    try{
        const U epoch=motion_sample::clockState.epoch,now=GetTickCount64();
        const bool paint=enabled.load()&&vice_layers::enabled()&&g_pluginsRun.load()&&
            motion_fx::worldReady&&getFocusEpoch()&&!vice_layers::local.ticket;
        std::lock_guard lock(mutex);
        const Card* newest=nullptr;
        for(auto& c:cards){
            if(!live(c,epoch,now)){c={};continue;}
            if(!newest||newest->id<c.id)newest=&c;
        }
        active=newest!=nullptr;
        if(!paint||!newest||g->retiring.load()==newest->layer.owner)return;
        const auto& items=newest->layer.committed->items;
        auto& list=draw::List();
        if(list.Pending()+items.size()>8192)return;
        for(const auto& item:items)list.AddShape(item);
    }catch(...){ /* keep the game's frame loop alive on allocation failure */ }
}
} // namespace vice_cards

static int ViceCardsFeature(std::string_view key){
    if(key=="hudTextCard"||key=="hudTextCardOpened"||key=="hudTextCardClear")return 0;
    if(key!="hudTextCardStatus")return -1;
    std::lock_guard lock(serviceMutex);
    if(!vice_world::published()||g->viceHost)return 0;
    return vice_world::bound(vice_hud::statusKey)?1:0;
}
SHVIX int hudTextCard(const char* sender,const char* text,uint64_t picture,float seconds,int layer) try{
    return vice_cards::post(_ReturnAddress(),sender,text,picture,seconds,layer);
}catch(...){return 0;}
SHVIX int hudTextCardStatus(int id){
    // Only the existing read-only message-status native may report a game status
    // (ViceHook src/spawn.cpp:1404,1471-1474). Never infer it from a HUD timer.
    if(id<=0||!vice_hud::caller(_ReturnAddress())||g->viceHost)return -1;
    if(id>=vice_cards::firstLocal){
        std::lock_guard lock(vice_cards::mutex);
        if(id<=vice_cards::issued)return -1;
    }
    vice_hud::SaveNative restore;
    std::uint64_t result{};
    return toolkit::call(vice_hud::statusKey,{12,static_cast<uint32_t>(id)},result)
           ?static_cast<int32_t>(result):-1;
}
// There is no phone-open observer in the standalone host. A HUD draw cannot supply one.
SHVIX BOOL hudTextCardOpened(int){return FALSE;}
SHVIX void hudTextCardClear(int id){vice_cards::clear(_ReturnAddress(),id);}
