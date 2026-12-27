// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <shvi/controls.h>
#include <windows.h>
#include <cstddef>
#include <cstdint>
#include <mutex>

namespace shvi {
// A single aggregate, never an event queue. The lock protects plain data
// only. In particular no Win32 or plugin calls are made while holding it.
class MouseHistory {
    mutable std::mutex lock_;
    shvi_mouse_history_v1 state_{};
    uint32_t focusEpoch_{1}, moveSeq_{};
    uint64_t moveTime_{};
    int64_t moveX_{},moveY_{};
    int lastX_{},lastY_{};
    bool havePoint_{};
    void* edgeOwner_{};
    shvi_key_edges_v1 edges_{};
    uint32_t serial_{};
    shvi_relative_mouse_v1 relativeLocked() const{
        return {sizeof(shvi_relative_mouse_v1),state_.epoch,state_.raw_seq,moveSeq_,
                state_.dx,state_.dy,moveX_,moveY_,state_.raw_ms,moveTime_};
    }
    void forgetLocked(){
        edgeOwner_=nullptr;
        edges_={};
    }
    void clearLocked(){
        forgetLocked();
        moveSeq_=0;
        moveTime_=0;
        moveX_=moveY_=0;
        havePoint_=false;
        const auto next=state_.epoch+1u;
        state_={};
        state_.size=sizeof(state_);
        state_.epoch=next?next:1u;
    }
public:
    MouseHistory(){clearLocked();}
    uint32_t focusEpoch() const{
        std::lock_guard guard(lock_);
        return focusEpoch_;
    }
    shvi_relative_mouse_v1 relative() const{
        std::lock_guard guard(lock_);
        return relativeLocked();
    }
    bool track(void* owner,int vk,uint32_t epoch){
        std::lock_guard guard(lock_);
        if(!owner||(edgeOwner_&&owner!=edgeOwner_))return false;
        if(!vk){forgetLocked();return true;}
        if(vk<8||vk>254||epoch!=focusEpoch_)return false;
        if(edgeOwner_)return edges_.vk==uint32_t(vk);
        edgeOwner_=owner;
        edges_.size=sizeof(edges_);
        edges_.focus_epoch=epoch;
        edges_.vk=uint32_t(vk);
        return true;
    }
    void removeOwner(void* owner){
        std::lock_guard guard(lock_);
        if(owner&&owner==edgeOwner_)forgetLocked();
    }
    bool readEdges(void* owner,int vk,uint32_t epoch,shvi_key_edges_v1& out)const{
        std::lock_guard guard(lock_);
        if(!owner||owner!=edgeOwner_||edges_.vk!=uint32_t(vk)||epoch!=focusEpoch_)return false;
        out=edges_;
        return true;
    }
    void onEdge(WPARAM vk,bool down,uint64_t time){
        std::lock_guard guard(lock_);
        if(!edgeOwner_||vk!=edges_.vk||down==(edges_.held!=0))return;
        if(down){
            if(++serial_==0)++serial_;
            edges_.held=1;
            edges_.down_seq=serial_;
            edges_.down_ms=time;
            edges_.down=relativeLocked();
        }else{
            edges_.held=0;
            edges_.up_seq=edges_.down_seq;
            edges_.up_ms=time<edges_.down_ms?edges_.down_ms:time;
            edges_.up=relativeLocked();
        }
    }
    void reset(bool lostFocus=true){
        std::lock_guard guard(lock_);
        if(lostFocus && ++focusEpoch_==0)focusEpoch_=1;
        clearLocked();
    }
    shvi_mouse_history_v1 snapshot() const{
        std::lock_guard guard(lock_);
        return state_;
    }
    void raw(const RAWINPUT& packet,UINT bytes,uint64_t now){
        constexpr UINT required=offsetof(RAWINPUT,data)+sizeof(RAWMOUSE);
        if(bytes<required||bytes>sizeof(packet)||packet.header.dwSize<required||
           packet.header.dwSize>bytes||packet.header.dwType!=RIM_TYPEMOUSE||
           GET_RAWINPUT_CODE_WPARAM(packet.header.wParam)!=RIM_INPUT)return;
        const RAWMOUSE& delta=packet.data.mouse;
        if((delta.usFlags&MOUSE_MOVE_ABSOLUTE)||(!delta.lLastX&&!delta.lLastY))return;
        std::lock_guard guard(lock_);
        constexpr int64_t limit=int64_t{1}<<56;
        if(state_.dx>=limit||state_.dy>=limit||state_.dx<=-limit||state_.dy<=-limit)clearLocked();
        state_.dx+=delta.lLastX;
        state_.dy+=delta.lLastY;
        state_.raw_ms=now;
        ++state_.raw_seq;
    }
    void position(int x,int y,int width,int height,uint64_t now,bool movement=true){
        std::lock_guard guard(lock_);
        if(x<0||y<0||x>=width||y>=height){
            if(movement)havePoint_=false;
            return;
        }
        if(movement){
            // Rebase on a centre warp. A click never creates a motion sample.
            const bool centre=(x==width/2||x==(width-1)/2)&&(y==height/2||y==(height-1)/2);
            constexpr int64_t limit=int64_t{1}<<56;
            if(moveX_>=limit||moveX_<=-limit||moveY_>=limit||moveY_<=-limit)clearLocked();
            if(!centre&&havePoint_&&(x!=lastX_||y!=lastY_)){
                moveX_+=x-lastX_;
                moveY_+=y-lastY_;
                moveTime_=now;
                ++moveSeq_;
            }
            lastX_=x;
            lastY_=y;
            havePoint_=true;
        }
        // Ignore the game warping the cursor to either centre pixel. Real
        // off-centre movement stays latched even if a warp follows immediately.
        if(x>=width/2-1&&x<=width/2+1&&y>=height/2-1&&y<=height/2+1)return;
        state_.x=float(x)/width;
        state_.y=float(y)/height;
        state_.move_ms=now;
        ++state_.move_seq;
    }
    // Only messages whose LPARAM is a signed client-space point. Wheel
    // and NC messages carry screen coordinates and must never enter here.
    static constexpr bool clientPoint(UINT msg){
        switch(msg){
        case WM_MOUSEMOVE:
        case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK:
        case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_RBUTTONDBLCLK:
        case WM_MBUTTONDOWN: case WM_MBUTTONUP: case WM_MBUTTONDBLCLK:
        case WM_XBUTTONDOWN: case WM_XBUTTONUP: case WM_XBUTTONDBLCLK:
            return true;
        default:return false;
        }
    }
    static bool focused(HWND game,HWND foreground,HWND focus){
        return game&&game==foreground&&game==focus;
    }
    void clientMessage(UINT msg,LPARAM l,int width,int height,uint64_t now){
        if(clientPoint(msg))
            position(static_cast<short>(LOWORD(l)),static_cast<short>(HIWORD(l)),width,height,now,msg==WM_MOUSEMOVE);
    }
    void observe(HWND game,UINT msg,WPARAM w,LPARAM l){
        if(msg==WM_KILLFOCUS||(msg==WM_ACTIVATEAPP&&!w)||msg==WM_NCDESTROY||
           msg==WM_SIZE||msg==WM_DPICHANGED||(msg==WM_ACTIVATE&&LOWORD(w)==WA_INACTIVE)){
            reset(msg!=WM_SIZE&&msg!=WM_DPICHANGED);
            return;
        }
        const bool down=msg==WM_KEYDOWN||msg==WM_SYSKEYDOWN;
        const bool key=down||msg==WM_KEYUP||msg==WM_SYSKEYUP;
        if(!key&&msg!=WM_INPUT&&!clientPoint(msg))return;
        // This function runs only on the game's existing window thread.
        // Ignore clicks delivered by capture after focus moved elsewhere.
        if(!focused(game,GetForegroundWindow(),GetFocus()))return;
        if(key){
            // Exclude repeats even when a request arrived mid-hold. Ignore
            // character messages entirely. Expand queue time across wrap.
            if(down&&(uintptr_t(l)&(uintptr_t{1}<<30)))return;
            const uint64_t now=GetTickCount64();
            const uint32_t age=uint32_t(now)-uint32_t(GetMessageTime());
            onEdge(w,down,InSendMessage()||age>now||age>0x7fffffffu?now:now-age);
            return;
        }
        if(msg==WM_INPUT){
            if(GET_RAWINPUT_CODE_WPARAM(w)!=RIM_INPUT||!l)return;
            // Read the game's own message only. Never register a device,
            // consume a buffered queue or take over default message cleanup.
            RAWINPUT packet{};
            UINT size=sizeof(packet);
            const UINT count=GetRawInputData(reinterpret_cast<HRAWINPUT>(l),RID_INPUT,&packet,&size,sizeof(RAWINPUTHEADER));
            if(count!=UINT(-1))raw(packet,count,GetTickCount64());
        }else{
            RECT client{};
            if(GetClientRect(game,&client))
                clientMessage(msg,l,client.right,client.bottom,GetTickCount64());
        }
    }
};
static_assert(offsetof(shvi_controls_v1,mouse_history)==72);
static_assert(offsetof(shvi_controls_v1,focus_epoch)==80);
static_assert(offsetof(shvi_controls_v1,physical_key_down)==88);
static_assert(offsetof(shvi_controls_v1,relative_mouse)==96);
static_assert(offsetof(shvi_controls_v1,track_key)==104);
static_assert(offsetof(shvi_controls_v1,key_edges)==112);
static_assert(offsetof(shvi_controls_v1,physical_keys)==120&&sizeof(shvi_controls_v1)==128);
static_assert(sizeof(shvi_key_edges_v1)==168&&offsetof(shvi_key_edges_v1,down)==40);
static_assert(sizeof(shvi_relative_mouse_v1)==64);
static_assert(sizeof(shvi_mouse_history_v1)==56&&sizeof(shvi_mouse_v1)==24);
} // namespace shvi
