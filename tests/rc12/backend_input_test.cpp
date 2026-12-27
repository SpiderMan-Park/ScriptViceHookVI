// SPDX-License-Identifier: GPL-3.0-or-later
// Standalone test. All ViceHook exports and focus observations are local
// doubles. No ASI, input device, window callback or game is loaded.
#include <windows.h>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string_view>
#include "../../src/core/input_block.h"
#include "../../src/core/vice_input.h"
#include "../../src/core/mouse_history.h"
#include "../../src/core/callbacks.h"

#define CHECK(e) do { if(!(e)){std::fprintf(stderr,"backend input check failed at %d: %s\n",__LINE__,#e);std::exit(1);} }while(false)
namespace shvi {
namespace log {void Write(const char*,...){}}
namespace input {
static BlockState state;
static HostKey external{};
void ExternalReader(HostKey fn){external=fn;}
uint32_t Supported(){return external?kBlockAll:0u;}
BlockState& State(){return state;}
}
using KeyboardHandler=void(*)(DWORD,WORD,BYTE,BOOL,BOOL,BOOL,BOOL);
struct ViceKeyEvent { DWORD key;WORD repeats;BYTE scan;BOOL extended,alt,previous,up; };
static thread_local const ViceKeyEvent* viceKeyEvent{};
struct TestCore {
    struct {bool latched{};bool Latched()const{return latched;}} guard;
    std::atomic<uint32_t> keyEpoch{};
    std::atomic<void*> retiring{};
    MouseHistory mouseHistory;
    CallbackList<uint32_t,int> keys;
};
static TestCore core;
static TestCore* g=&core;
static std::atomic<bool> g_pluginsRun=true;

namespace fake {
static HMODULE host=reinterpret_cast<HMODULE>(uintptr_t(10)),self=reinterpret_cast<HMODULE>(uintptr_t(20));
static HMODULE child=reinterpret_cast<HMODULE>(uintptr_t(30)),other=reinterpret_cast<HMODULE>(uintptr_t(40));
static HWND window=reinterpret_cast<HWND>(uintptr_t(50));
static KeyboardHandler handler;
static bool front=true,visible=true,keyboard=true,connected=true,present=true,decline=false;
static float left=.3f;
static uint32_t flags{},padMask{};
static int pushes{},pops{},releases{},resolved{},blocked{},topId{},calls{};
static int keys[2]{};
static HWND foreground(){return front?window:nullptr;}
static DWORD pid(HWND,DWORD* p){*p=GetCurrentProcessId();return 5;}
static BOOL gui(DWORD,GUITHREADINFO* out){out->hwndFocus=keyboard?window:nullptr;return TRUE;}
static BOOL rect(HWND,RECT* out){*out={0,0,1000,500};return TRUE;}
static void keyboardHandlerRegister(KeyboardHandler relay){
    CHECK(!handler);handler=relay;
    if(decline)throw 1;
}
static void keyboardHandlerUnregister(KeyboardHandler relay){CHECK(handler==relay);handler=nullptr;}
static BOOL gameInView(){return visible;}
static BOOL keyIsDown(int vk){++calls;return front && vk=='R';}
static int keyToText(DWORD,char* out,int cap){if(cap<2)return 0;out[0]='R';out[1]=0;return 1;}
static BOOL getPadState(shvi_pad_v1* out){*out={0x1000,51,82,-32768,330,108,32767};return connected;}
static int getPadKind(){return 2;}
static BOOL getMouseState(shvi_mouse_v1* out){
    CHECK(out->size==24);out->x=left;out->y=.25f;out->inside=1;out->wheel=120;
    return front;
}
static void blockGameInput(uint32_t mask){flags|=mask;}
static void blockGameKey(int vk){CHECK(blocked<2);keys[blocked++]=vk;}
static BOOL holdGamePad(HMODULE owner,const char*,uint32_t bits){CHECK(owner==self);padMask=bits;return TRUE;}
static int inputOwnerPush(HMODULE owner,const char*,uint32_t mask){
    CHECK(owner==self && !(mask&~15u));return topId=++pushes;
}
static BOOL inputOwnerPop(int id){++pops;if(topId==id)topId=0;return TRUE;}
static BOOL inputOwnerIsTop(int id){return id==topId;}
static int inputOwnerTop(char*,int){return topId;}
static int inputClaim(HMODULE owner,const char*,const int*,int,const char*){CHECK(owner==self);return 80;}
static void inputRelease(int id){CHECK(id==80);++releases;}
static int inputConflicts(int id,char*,int){return id==80?2:-1;}
static int inputClaimsText(char*,int){return 40;}
static FARPROC resolve(HMODULE source,const char* name){
    CHECK(source==host);++resolved;
#define MATCH(n) if(std::string_view(name)==#n)return std::bit_cast<FARPROC>(&n)
    MATCH(keyboardHandlerRegister);MATCH(keyboardHandlerUnregister);
    MATCH(gameInView);MATCH(keyIsDown);MATCH(keyToText);MATCH(getPadState);MATCH(getPadKind);MATCH(getMouseState);
    MATCH(blockGameInput);MATCH(blockGameKey);MATCH(holdGamePad);
    MATCH(inputOwnerPush);MATCH(inputOwnerPop);MATCH(inputOwnerIsTop);MATCH(inputOwnerTop);
    MATCH(inputClaim);MATCH(inputRelease);MATCH(inputConflicts);
    if(present){MATCH(inputClaimsText);}
#undef MATCH
    return nullptr;
}
}
#define GetProcAddress fake::resolve
#define GetForegroundWindow fake::foreground
#define GetGUIThreadInfo fake::gui
#define GetWindowThreadProcessId fake::pid
#define GetClientRect fake::rect
#include "../../src/core/vice_backend_input.inc"
#undef GetProcAddress
#undef GetForegroundWindow
#undef GetGUIThreadInfo
#undef GetWindowThreadProcessId
#undef GetClientRect

static void relay(DWORD vk,WORD count,BYTE scan,BOOL ext,BOOL alt,BOOL before,BOOL up){
    vice_backend_input::onKey(vk,count,scan,ext,alt,before,up);
}
struct Count {int down{},up{};};
static void callback(uint32_t vk,int down,void* context){
    auto& c=*static_cast<Count*>(context);
    CHECK(vk=='R' && viceKeyEvent && viceKeyEvent->scan==19 && viceKeyEvent->alt==1);
    if(down)++c.down;else ++c.up;
}
}
int main(){
    using namespace shvi;
    namespace host=shvi::fake;
    namespace bridge=shvi::vice_backend_input;
    CHECK(!bridge::active() && bridge::block(1)==SHVI_E_UNSUPPORTED);
    host::present=false;
    CHECK(!bridge::attach(host::host,host::self,relay) && !host::handler && !input::external);
    host::present=true;host::decline=true;
    CHECK(!bridge::attach(host::host,host::self,relay) && !host::handler && !input::external);
    host::decline=false;host::resolved=0;
    CHECK(bridge::attach(host::host,host::self,relay) && bridge::active());
    CHECK(!bridge::attach(host::host,host::self,relay));
    CHECK(host::resolved==19 && host::handler==relay && input::external && input::external('R'));
    CHECK(!bridge::key(255) && !bridge::key(0) && host::calls==1);
    CHECK(bridge::block(16)==SHVI_E_INVALID_ARG && !host::flags);
    CHECK(bridge::block(12)==SHVI_OK && host::flags==12);
    CHECK(bridge::hold(host::child,"Child",0x10010) && host::padMask==0x10000);
    CHECK(!bridge::hold(host::child,"Child",16) && !bridge::hold(host::child,"Child",0x80000000u));
    input::State().Request(3);
    for(const int vk:{'W','R','W'})CHECK(input::State().RequestKey(vk));
    bridge::publish();
    CHECK(host::flags==15 && host::blocked==2 && host::keys[0]=='R' && host::keys[1]=='W');
    input::State().Publish(100);
    bridge::publish();
    CHECK(host::blocked==2 && !input::State().Blocks(1,600));
    host::blocked=0;
    CHECK(bridge::blockKey(255)==SHVI_E_INVALID_ARG && bridge::blockKey('T')==SHVI_OK);
    CHECK(host::blocked==1 && host::keys[0]=='T');
    vice_input::ReleaseLatch latch;
    CHECK(latch.filter(1,1)==1 && latch.filter(1,0)==1 && latch.filter(1,0,false)==0);
    shvi_pad_v1 pad{};
    CHECK(bridge::kind()==2 && bridge::pad(&pad)==1 && pad.rt==82 && pad.lx==-32768 && pad.ry==32767);
    host::connected=false;pad={};
    CHECK(!bridge::pad(&pad) && !pad.buttons);
    shvi_mouse_v1 mouse{};
    CHECK(bridge::mouse(&mouse) && mouse.wheel==120 && mouse.size==24);
    char name[32]{};
    CHECK(bridge::text('R',name,32)==1 && name[0]=='R');
    const auto epoch=bridge::focus();
    CHECK(epoch && bridge::view());
    host::left=.4f;bridge::tick();
    const auto delta=g->mouseHistory.relative();
    CHECK(!delta.raw_seq && delta.move_dx==100);
    CHECK(g->mouseHistory.track(host::child,'R',epoch));
    bridge::track(host::child);
    Count a,b;
    CHECK(g->keys.Add(host::child,callback,&a) && g->keys.Add(host::other,callback,&b));
    const auto press=[](int up){host::handler('R',1,19,0,1,up,up);CHECK(!viceKeyEvent);};
    const int first=bridge::push(host::child,"First",3);
    CHECK(first && bridge::isTop(first) && bridge::top(name,32)==first);
    press(0);
    shvi_key_edges_v1 sample{};
    CHECK(g->mouseHistory.readEdges(host::child,'R',epoch,sample) && sample.held);
    const int second=bridge::push(host::other,"Second",4);
    CHECK(second && bridge::muted(host::child) && !bridge::muted(host::other));
    press(1);press(0);
    CHECK(a.down==1 && a.up==1 && b.down==2 && b.up==1);
    CHECK(g->mouseHistory.readEdges(host::child,'R',epoch,sample) && !sample.held);
    CHECK(!bridge::pop(999) && !host::pops && bridge::pop(second));
    // There is only one official keyboard relay, in the parent ASI. When
    // another ASI covers its owner, the unowned sibling must also stop
    // polling. Releasing the key still has to reach both children.
    host::topId=first;
    CHECK(!bridge::muted(host::child) && !bridge::muted(host::other));
    const auto poll=[](HMODULE m){return !bridge::muted(m) && bridge::key('R');};
    CHECK(poll(host::other));
    host::topId=999;
    CHECK(!poll(host::child) && !poll(host::other) && bridge::muted(nullptr));
    press(0);press(1);
    CHECK(a.down==1 && b.down==2 && a.up==2 && b.up==2);
    host::topId=first;
    CHECK(poll(host::child) && poll(host::other));
    const int keys[]{'R',VK_SHIFT};
    CHECK(bridge::claim(host::child,"Child",keys,2,"Action")==80);
    CHECK(bridge::conflicts(80,name,32)==2 && bridge::claims(name,32)==40);
    bridge::release(999);
    CHECK(!host::releases);
    bridge::removeOwner(host::child);
    CHECK(host::pops==2 && host::releases==1);
    host::topId=999;
    CHECK(poll(host::child) && poll(host::other) && !bridge::muted(nullptr));
    host::topId=0;
    host::keyboard=false;
    CHECK(!bridge::focus());
    host::keyboard=true;
    CHECK(bridge::focus()!=epoch && !g->mouseHistory.readEdges(host::child,'R',epoch,sample));
    host::front=false;host::connected=true;
    CHECK(!bridge::focus() && bridge::pad(&pad)==1 && !bridge::mouse(&mouse));
    host::front=true;
    CHECK(bridge::push(host::child,"Third",3) && bridge::claim(host::child,"Child",keys,2,"Action"));
    g_pluginsRun=false;
    CHECK(!bridge::key('R') && bridge::block(1)==SHVI_E_NOT_READY);
    CHECK(bridge::blockKey('W')==SHVI_E_NOT_READY && host::blocked==1);
    bridge::reset();
    CHECK(host::pops==3 && host::releases==1);
    g_pluginsRun=true;g->guard.latched=true;
    CHECK(!bridge::key('R') && !bridge::view() && bridge::block(1)==SHVI_E_BLOCKED);
    bridge::detach();
    CHECK(!host::handler && !input::external && !bridge::active() && host::releases==2);
    g->guard.latched=false;
    CHECK(bridge::attach(host::host,host::self,nullptr) && host::handler==bridge::onKey);
    CHECK(!bridge::push(host::child,"",1) && !bridge::push(host::child,"Bad mask",16));
    g->retiring=host::child;
    CHECK(!bridge::push(host::child,"Retiring",1));
    CHECK(!bridge::claim(host::child,"Child",keys,2,"Action"));
    CHECK(bridge::push(host::other,"Active",3)>0);
    bridge::detach();
    CHECK(host::pops==4 && !host::handler && !input::external);
    relay('R',1,19,0,1,0,0);
    CHECK(a.down==1 && b.down==2);
    std::puts("Vice input bridge: binding, ownership, focus, device, block and cleanup checks passed.");
    return 0;
}
