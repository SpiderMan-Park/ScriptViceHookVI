// SPDX-License-Identifier: GPL-3.0-or-later
// Story HUD compatibility. The existing subtitle API uses the mission objective
// slot and cannot tell who owns it. Keep our objectives on a separate layer.
// Help messages have real game handles. Never infer game status from a timer.
namespace vice_hud {
enum class Kind { Objective, Prompt, Hint, Tip, Toast };
using U=std::uint64_t;
static constexpr auto contextA=Joaat("INPUT_CONTEXT_A");
static constexpr auto statusKey="_0x333B03B7D4BE2E66";
static_assert(contextA==0x5181713Du);
struct Entry {
    void* owner{};
    U epoch{},until{},native{},publication{};
    int token{};
    Kind kind{};
    uint32_t action{},focus{},pressedFrame{};
    bool pressed{};
    char text[512]{};
};
static std::mutex mutex;
static std::atomic<bool> active{};
static Entry objective{},prompts[4]{},messages[6]{};
static int lastToken{};

// These helpers run only under mutex. No game, focus, registry or graphics
// query may be made with it held. Unload can run outside the script turn.
static bool live(const Entry& e,U epoch,U now){
    return e.owner && e.epoch==epoch && (!e.until||now<e.until);
}
static void reset(){
    if(!active.load())return;
    std::lock_guard lock(mutex);
    objective={};
    for(auto& e:prompts)e={};
    for(auto& e:messages)e={};
    active=false;
}
static void removeOwner(void* owner){
    if(!owner||!active.load())return;
    std::lock_guard lock(mutex);
    if(objective.owner==owner)objective={};
    for(auto& e:prompts)if(e.owner==owner)e={};
    // A script native cannot be called by the unloading thread. Posted Help
    // requests have a finite game lifetime even if their plugin disappears.
    for(auto& e:messages)if(e.owner==owner)e={};
}
static void* caller(void* site){
    return motion_fx::ready()&&motion_fx::worldReady&&motion_sample::clockState.epoch
           ?canvasOwner(site):nullptr;
}
static bool valid(const char* text){
    if(!text||!*text)return false;
    const size_t n=strnlen_s(text,256);
    if(n>255)return false;
    for(size_t i=0;i<n;++i){
        const auto c=static_cast<unsigned char>(text[i]);
        if(c<32||c==127)return false;
    }
    return MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text,static_cast<int>(n),nullptr,0)>0;
}
static bool available(){
    if(!g->overlayAvailable)return false;
    if(vice_backend_draw::active())return true;
    const auto s=overlay::GetStatus();
    return s.attached&&!s.disabled;
}
static int put(Entry& e){
    if(lastToken==INT_MAX)return 0;
    e.token=++lastToken;
    active=true;
    return e.token;
}
static int message(void* site,Kind kind,const char* title,const char* body,float seconds){
    void* owner=caller(site);
    if(!owner||!valid(body)||(title&&*title&&!valid(title))||!(seconds>0&&seconds<=60))return 0;
    Entry m{};
    m.owner=owner;
    m.epoch=motion_sample::clockState.epoch;
    m.kind=kind;
    // SHVI posts type 4. Its one text field holds both title and body.
    std::snprintf(m.text,sizeof m.text,"%s%s%s",title?title:"",title&&*title?" ":"",body);
    const auto ms=static_cast<int>(std::ceil(seconds*1000.f));
    const auto now=GetTickCount64();
    m.until=now+static_cast<U>(ms);
    Entry* slot=nullptr;
    {
        std::lock_guard lock(mutex);
        for(auto& e:messages)if(!live(e,m.epoch,now)){slot=&e;break;}
        if(!slot||!put(m))return 0;
        *slot=m;
    }
    int rc=SHVI_E_UNSUPPORTED;
    U native{};
    if(kind!=Kind::Toast)rc=ApiHudHelpShow(m.text,ms,&native);
    // Do not submit a second message after an ambiguous native failure.
    const bool posted=rc==SHVI_OK&&native;
    const bool local=!posted&&(rc==SHVI_E_UNSUPPORTED||rc==SHVI_OK)&&available();
    std::lock_guard lock(mutex);
    if(slot->token!=m.token)return 0;
    if(!posted&&!local){*slot={};return 0;}
    slot->native=posted?native:0;
    return m.token;
}
static void clear(void* site,Kind kind,int token){
    void* owner=caller(site);
    if(!owner||token<=0)return;
    U native{};
    {
        std::lock_guard lock(mutex);
        const auto epoch=motion_sample::clockState.epoch,now=GetTickCount64();
        for(auto& e:messages){
            if(e.token!=token||e.kind!=kind||e.owner!=owner||!live(e,epoch,now))continue;
            native=e.native;
            if(!native)e={};
            break;
        }
    }
    if(native&&ApiHudHelpClear(native)==SHVI_OK){
        std::lock_guard lock(mutex);
        for(auto& e:messages)if(e.token==token)e={};
    }
}
static int prompt(void* site,const char* text,uint32_t action){
    void* owner=caller(site);
    if(!owner||!action||!valid(text)||!ApiNativeExists(EngineHash("IS_CONTROL_JUST_PRESSED"))||
       !ApiNativeExists(EngineHash("GET_FRAME_COUNT"))||!available())return 0;
    Entry p{};
    p.owner=owner;
    p.epoch=motion_sample::clockState.epoch;
    p.kind=Kind::Prompt;
    p.action=action;
    const char* label=action==contextA?"E / A":action==Joaat("INPUT_CONTEXT_B")?"B":
        action==Joaat("INPUT_CONTEXT_X")?"X":action==Joaat("INPUT_CONTEXT_Y")?"Y":nullptr;
    if(label)std::snprintf(p.text,sizeof p.text,"[%s]  %s",label,text);
    else std::snprintf(p.text,sizeof p.text,"[%08X]  %s",static_cast<unsigned>(action),text);
    std::lock_guard lock(mutex);
    Entry* slot=nullptr;
    for(auto& e:prompts){
        if(!e.owner||e.epoch!=p.epoch){if(!slot)slot=&e;}
        else if(e.action==action)return 0; // A press belongs to one choice.
    }
    if(!slot||!put(p))return 0;
    *slot=p;
    return p.token;
}
struct SaveNative {
    Staging saved=staging;
    ~SaveNative(){staging=saved;}
};
static BOOL poll(void* site,int token,bool press){
    void* owner=caller(site);
    if(!owner||token<=0||(press&&vice_control::muted(owner)))return FALSE;
    const auto focus=getFocusEpoch();
    if(!focus)return FALSE;
    const auto epoch=motion_sample::clockState.epoch;
    const auto publication=draw::List().Generation();
    uint32_t action{};
    {
        std::lock_guard lock(mutex);
        for(const auto& p:prompts)
            if(p.owner==owner&&p.epoch==epoch&&p.token==token&&p.focus==focus&&
               p.publication&&p.publication==publication)action=p.action;
    }
    if(!action)return FALSE;
    if(!press)return TRUE;
    SaveNative restore;
    U down{},frame{};
    if(!toolkit::call("IS_CONTROL_JUST_PRESSED",{0,action},down)||motionFxFlag(down)!=1||
       !toolkit::call("GET_FRAME_COUNT",{},frame)||getFocusEpoch()!=focus||vice_control::muted(owner))return FALSE;
    std::lock_guard lock(mutex);
    for(auto& p:prompts){
        if(p.token!=token||p.owner!=owner||p.epoch!=epoch||p.focus!=focus)continue;
        if(p.pressed&&p.pressedFrame==uint32_t(frame))return FALSE;
        p.pressed=true;
        p.pressedFrame=uint32_t(frame);
        return TRUE;
    }
    return FALSE;
}
// Wrap on UTF-8 boundaries. No GDI creation or file access on the tick path.
static void panel(const char* text,float center,float top,float width,float height){
    char lines[536]{};
    size_t used=0;
    int columns=0,rows=1;
    for(const auto* p=reinterpret_cast<const unsigned char*>(text);*p;++p){
        if((*p&0xc0)!=0x80){
            const int cells=*p<128?1:2;
            if(columns+cells>60){lines[used++]='\n';columns=0;++rows;}
            columns+=cells;
        }
        lines[used++]=static_cast<char>(*p);
    }
    const float size=(std::min)({.023f,width/36.f,(height-.006f)/float(rows)});
    const float h=float(rows)*size+.012f;
    auto& list=draw::List();
    list.AddRect(center-width*.5f,top,width,h,0x10151ddeu);
    list.AddText(std::string_view(lines,used),center,top+.006f,size/overlay::kTextScale,0xffffffffu,1);
}
static void drawFrame(){
    if(!active.load())return;
    const auto epoch=motion_sample::clockState.epoch;
    const auto now=GetTickCount64();
    const auto focus=getFocusEpoch();
    const auto publication=draw::List().Generation()+1;
    const bool paint=focus&&g->overlayAvailable&&motion_fx::worldReady;
    std::lock_guard lock(mutex);
    bool any=false;
    auto keep=[&](Entry& e){
        if(!e.owner)return false;
        if(!live(e,epoch,now)){e={};return false;}
        any=true;
        return true;
    };
    try {
        if(keep(objective)&&paint)panel(objective.text,.5f,.794f,.72f,.092f);
        float y=.12f;
        for(auto& e:messages)if(keep(e)&&!e.native&&paint){
            panel(e.text,.27f,y,.46f,.085f);
            y+=.1f;
        }
        y=.67f;
        for(auto& p:prompts)if(keep(p)){
            p.focus=0;
            p.publication=0;
            if(!paint)continue;
            panel(p.text,.745f,y,.45f,.089f);
            y-=.098f;
            p.focus=focus;
            p.publication=publication;
        }
        active=any;
    } catch(...){ /* A failed draw never arms a prompt for the next frame. */ }
}
} // namespace vice_hud

static int ViceHudFeature(std::string_view key){
    if(key=="hudSubtitleCount")return 0;
    const bool hint=key=="hudHint"||key=="hudHintClear"||key=="hudNotice"||key=="hudNoticeClear";
    const bool objective=key=="hudObjective"||key=="hudObjectiveGet"||key=="hudObjectiveClear";
    const bool prompt=key=="hudPrompt"||key=="hudPromptFor"||key=="hudPromptPressed"||
                      key=="hudPromptShown"||key=="hudPromptDelete";
    if(!hint&&!objective&&!prompt&&key!="hudMessageStatus")return -1;
    if(!ProbeCapability("natives")||ApiGameBuild()!=1794606036u||g->portable||g->adapter)return 0;
    if(key=="hudMessageStatus")return ApiNativeExists(EngineHash(vice_hud::statusKey));
    if(hint)return 1;
    return ProbeCapability("canvas")&&(!prompt||(ApiNativeExists(EngineHash("IS_CONTROL_JUST_PRESSED"))&&
                                                  ApiNativeExists(EngineHash("GET_FRAME_COUNT"))));
}
SHVIX BOOL hudObjective(const char* text,int ms){
    using namespace vice_hud;
    void* owner=caller(_ReturnAddress());
    if(!owner||ms<0||ms>60000||!valid(text)||!available())return FALSE;
    vice_hud::Entry e{};
    e.owner=owner;
    e.epoch=motion_sample::clockState.epoch;
    const auto now=GetTickCount64();
    if(ms)e.until=now+static_cast<U>(ms);
    std::snprintf(e.text,sizeof e.text,"%s",text);
    std::lock_guard lock(mutex);
    if(live(objective,e.epoch,now)&&objective.owner!=owner)return FALSE;
    objective=e;
    active=true;
    return TRUE;
}
SHVIX BOOL hudObjectiveClear(){
    using namespace vice_hud;
    void* owner=caller(_ReturnAddress());
    if(!owner)return FALSE;
    std::lock_guard lock(mutex);
    if(objective.owner!=owner||!live(objective,motion_sample::clockState.epoch,GetTickCount64()))return FALSE;
    objective={};
    return TRUE;
}
SHVIX int hudObjectiveGet(char* out,int cap){
    using namespace vice_hud;
    if(out&&cap>0)*out=0;
    if(!caller(_ReturnAddress())||!g->overlayAvailable)return -1;
    std::lock_guard lock(mutex);
    if(!live(objective,motion_sample::clockState.epoch,GetTickCount64()))return 0;
    return vice::text(objective.text,out,cap);
}
SHVIX int hudHint(const char* title,const char* body,float seconds){
    return vice_hud::message(_ReturnAddress(),vice_hud::Kind::Hint,title,body,seconds);
}
SHVIX void hudHintClear(int id){vice_hud::clear(_ReturnAddress(),vice_hud::Kind::Hint,id);}
SHVIX int hudMessageStatus(int id){
    using namespace vice_hud;
    void* owner=caller(_ReturnAddress());
    if(!owner||id<=0)return -1;
    U native{};
    {
        std::lock_guard lock(mutex);
        const auto now=GetTickCount64();
        for(const auto& e:messages)
            if(e.token==id&&e.owner==owner&&e.kind==Kind::Hint&&live(e,motion_sample::clockState.epoch,now))
                native=e.native;
    }
    if(!native||native>UINT32_MAX)return -1;
    SaveNative restore;
    U result{};
    return toolkit::call(statusKey,{4,native},result)?static_cast<int32_t>(result):-1;
}
SHVIX int hudNotice(int kind,const char* text,float seconds){
    if(kind!=4&&kind!=11)return 0;
    return vice_hud::message(_ReturnAddress(),kind==4?vice_hud::Kind::Tip:vice_hud::Kind::Toast,nullptr,text,seconds);
}
SHVIX void hudNoticeClear(int kind,int id){
    if(kind==4||kind==11)vice_hud::clear(_ReturnAddress(),kind==4?vice_hud::Kind::Tip:vice_hud::Kind::Toast,id);
}
SHVIX int hudPrompt(const char* text){
    return vice_hud::prompt(_ReturnAddress(),text,vice_hud::contextA);
}
SHVIX int hudPromptFor(const char* text,uint32_t controlAction){
    return vice_hud::prompt(_ReturnAddress(),text,controlAction);
}
SHVIX BOOL hudPromptPressed(int handle){return vice_hud::poll(_ReturnAddress(),handle,true);}
SHVIX BOOL hudPromptShown(int handle){return vice_hud::poll(_ReturnAddress(),handle,false);}
SHVIX void hudPromptDelete(int handle){
    using namespace vice_hud;
    void* owner=caller(_ReturnAddress());
    if(!owner||handle<=0)return;
    std::lock_guard lock(mutex);
    for(auto& e:prompts)
        if(e.token==handle&&e.owner==owner&&e.epoch==motion_sample::clockState.epoch)e={};
}
// SHVI's local sequence also advances on clears. It is not the game's counter.
SHVIX int hudSubtitleCount(){return -1;}
