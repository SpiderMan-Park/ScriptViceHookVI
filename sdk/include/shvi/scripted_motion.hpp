// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "shvi.h"
#include "motion_fx.h"
#include "bone.h"
#include <cstddef>
#include <cmath>
#include <initializer_list>

namespace shvi::motion {
constexpr uint32_t key(const char* text) noexcept {
    uint32_t n=0;
    while(*text){
        unsigned c=static_cast<unsigned char>(*text++);
        if(c>='A'&&c<='Z')c+=32;
        n+=c;n+=n<<10;n^=n>>6;
    }
    n+=n<<3;n^=n>>11;return n+(n<<15);
}
static_assert(key("core")==0xc27bfea1u);

// Native 1.0.2.1 parameters. Reserved bytes must stay zero. A finite
// duration bounds playback even when the caller's script is unloaded.
struct alignas(16) Clip {
    uint64_t header{};
    uint32_t dict{},name{};
    float phase{},rate{1},weight{1};
    uint32_t filter{};
    float fadeIn{.055f},fadeOut{.095f};
    int32_t duration{};
    uint32_t reserved[3]{};
    uint64_t flags{16|32},secondary{1},ik{};
    float blendOverride{-1};
    uint32_t extra[15]{};
};
static_assert(sizeof(Clip)==0x90 && alignof(Clip)==16);
static_assert(offsetof(Clip,dict)==8 && offsetof(Clip,duration)==0x28);
static_assert(offsetof(Clip,flags)==0x38 && offsetof(Clip,blendOverride)==0x50);
static_assert(offsetof(Clip,secondary)==0x40 && offsetof(Clip,ik)==0x48);
static_assert(offsetof(Clip,phase)==0x10 && offsetof(Clip,rate)==0x14);

struct Script {
    const shvi_api* api{};
    int (*error)(){};
    using U=uint64_t;
    bool ready()const noexcept{
        return api&&error&&SHVI_API_HAS(api,native_exists)&&api->game_build&&api->game_build()==1794606036u&&
            api->is_blocked&&!api->is_blocked()&&api->native_init&&api->native_push64&&api->native_call&&api->native_exists;
    }
private:
    bool dispatch(const char* name,std::initializer_list<U> args,U* result,int* status)const{
        if(!ready())return false;
        U h=shvi_engine_hash(name);
        if(api->native_exists(h)!=1)return false;
        api->native_init(h);
        for(U a:args)api->native_push64(a);
        const auto* reply=api->native_call();
        if(!reply&&!status)return false;
        const int rc=error();
        if(status)*status=(!reply&&rc==SHVI_OK)?SHVI_E_FAILED:rc;
        if(!reply||rc!=SHVI_OK)return false;
        if(result)*result=*reply;
        return true;
    }
public:
    bool call(const char* name,std::initializer_list<U> args,U* result=nullptr)const{
        return dispatch(name,args,result,nullptr);
    }
    // -1 unavailable, 0 false, 1 true. Never treat dispatch as playback.
    int check(const char* n,std::initializer_list<U> a)const{
        U r=0;
        if(!call(n,a,&r)||uint8_t(r)>1)return -1;
        return int(uint8_t(r));
    }
    int playing(shvi_entity_ref ped,const Clip& c)const{
        if(!(ped.lo|ped.hi)||!c.dict||!c.name)return -1;
        return check("IS_ENTITY_PLAYING_ANIM",{ped.lo,ped.hi,c.dict,c.name,1});
    }
    // true means dispatch accepted, not playback. On false, SHVI_OK means
    // PLAY_ENTITY_SCRIPTED_ANIM was never called. A nonzero result belongs
    // to that dispatch, including NOT_READY or an uncertain failure. Do
    // not issue an alternative task on an unknown or timed-out receipt.
    bool submit_checked(shvi_entity_ref ped,const Clip& c,int& result)const{
        result=SHVI_OK;
        // A finite secondary hold can outlast a short action. Never extend
        // a primary locomotion takeover or accept an indefinite duration.
        const int32_t limit=c.secondary==1&&(c.flags&2u)!=0?30000:5000;
        if(!(ped.lo|ped.hi)||!c.dict||!c.name||c.duration<1||c.duration>limit||
           !(c.rate>=.25f&&c.rate<=2.5f&&c.phase>=0&&c.phase<1&&c.weight>0&&c.weight<=1&&
             c.fadeIn>=0&&c.fadeIn<=1&&c.fadeOut>=0&&c.fadeOut<=1))return false;
        if(check("HAS_ANIM_DICT_LOADED",{c.dict})!=1||playing(ped,c)!=0)return false;
        return dispatch("PLAY_ENTITY_SCRIPTED_ANIM",{ped.lo,ped.hi,shvi_p2u(&c)},nullptr,&result);
    }
    bool submit(shvi_entity_ref ped,const Clip& c)const{
        int result{};
        return submit_checked(ped,c,result);
    }
    bool stop(shvi_entity_ref ped,const Clip& c)const{
        return playing(ped,c)==1&&call("STOP_ANIM_TASK",{ped.lo,ped.hi,c.dict,c.name,shvi_f2u(-4.f)});
    }
    // Typed adapters for named 1.0.2.1 entries. A successful setter only
    // means dispatch. All calls use the existing script-owner context.
    struct Point { float x{},y{},z{}; };
private:
    static bool finite(Point p){
        return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);
    }
    static U xy(Point p){return shvi_f2u(p.x)|(shvi_f2u(p.y)<<32);}
    bool pointResult(const char* name,std::initializer_list<U> args,Point& out)const{
        if(!ready())return false;
        const U hash=shvi_engine_hash(name);
        if(api->native_exists(hash)!=1)return false;
        api->native_init(hash);
        for(U a:args)api->native_push64(a);
        const auto* r=api->native_call();
        if(!r)return false;
        const Point value{shvi_u2f(r[0]),shvi_u2f(r[0]>>32),shvi_u2f(r[1])};
        if(error()!=SHVI_OK||!finite(value))return false;
        out=value;
        return true;
    }
    bool scalar(const char* name,std::initializer_list<U> args,float& out,float low,float high)const{
        U bits{};
        if(!call(name,args,&bits))return false;
        const float value=shvi_u2f(bits);
        if(!(value>=low&&value<=high))return false;
        out=value;
        return true;
    }
public:
    bool phase(shvi_entity_ref ped,const Clip& clip,float& out)const{
        return playing(ped,clip)==1&&scalar("GET_ENTITY_ANIM_CURRENT_TIME",
            {ped.lo,ped.hi,clip.dict,clip.name},out,0.f,1.f);
    }
    // Start only. No stop/restart emulation of pause or in-place seeking.
    bool submit_at(shvi_entity_ref ped,Clip clip,float start,float speed)const{
        clip.phase=start;
        clip.rate=speed;
        return submit(ped,clip);
    }
    // Use only clips authored for this rig.
    // Track compatibility and locomotion belong to the plugin. No teleport,
    // body pin, forced task clear, automatic loop or blanket animation stop.
    bool submit_upper_body(shvi_entity_ref ped,Clip clip,bool loop)const{
        clip.flags=16u|32u|(loop?1u:0u);
        clip.secondary=1;
        return submit(ped,clip);
    }
    bool submit_full_body(shvi_entity_ref ped,Clip clip,bool loop)const{
        clip.flags=loop?1u:0u;
        clip.secondary=0;
        clip.filter=0;
        return submit(ped,clip);
    }
    bool bone_position(shvi_entity_ref ped,int index,Point& out)const{
        return shvi_bone_index_valid(uint32_t(index))&&(ped.lo|ped.hi)&&check("DOES_ENTITY_EXIST",{ped.lo,ped.hi})==1&&
            pointResult("GET_WORLD_POSITION_OF_ENTITY_BONE",{ped.lo,ped.hi,uint32_t(index)},out);
    }
    bool bone_index(shvi_entity_ref ped,int boneId,int& out)const{
        U value{};
        const uint32_t boneKey=uint32_t(boneId);
        if(!shvi_bone_key_valid(boneKey)||!(ped.lo|ped.hi)||check("DOES_ENTITY_EXIST",{ped.lo,ped.hi})!=1||
           !call("GET_PED_BONE_INDEX",{ped.lo,ped.hi,boneKey},&value)||
           !shvi_bone_index_valid(uint32_t(value)))return false;
        out=int(uint32_t(value));
        return true;
    }
    // A verified entity-local offset alternative to per-bone resolution.
    // The caller supplies a live entity reference and renews on game ticks.
    bool follow_offset(const shvi_motion_fx_v1* fx,int& token,uint32_t effect,
                       shvi_entity_ref entity,Point offset,float scale,uint32_t ttlMs)const{
        if(!fx||fx->size<offsetof(shvi_motion_fx_v1,stop)+sizeof(fx->stop)||fx->abi_major!=1||
           !fx->emit||!fx->stop||token<0||!effect||!(scale>0&&scale<=10)||!ttlMs||ttlMs>600||
           !(entity.lo|entity.hi)||!finite(offset))return false;
        Point pos{};
        if(!pointResult("GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS",
                       {entity.lo,entity.hi,xy(offset),shvi_f2u(offset.z)},pos)||
           (pos.x==0&&pos.y==0&&pos.z==0))return false;
        const int next=fx->emit(token,effect,pos.x,pos.y,pos.z,scale,ttlMs);
        if(next<=0)return false;
        token=next;
        return true;
    }
    // Reposition an owned world-space loop each tick. Keep the prior token
    // on failure for explicit stop. This does not create a native attachment.
    bool follow_bone(const shvi_motion_fx_v1* fx,int& token,uint32_t effect,
                     shvi_entity_ref ped,int index,float scale,uint32_t ttlMs)const{
        if(!fx||fx->size<offsetof(shvi_motion_fx_v1,stop)+sizeof(fx->stop)||fx->abi_major!=1||!fx->emit||!fx->stop||
           token<0||!effect||!(scale>0&&scale<=10)||!ttlMs||ttlMs>600)return false;
        Point pos{};
        if(!bone_position(ped,index,pos)||(pos.x==0&&pos.y==0&&pos.z==0))return false;
        const int next=fx->emit(token,effect,pos.x,pos.y,pos.z,scale,ttlMs);
        if(next<=0)return false;
        token=next;
        return true;
    }
    // Use handles owned by the caller. The caller is responsible for
    // disabling script rendering and releasing its cameras on every exit.
    // Pass explicit engine flags. No title-specific camera defaults.
    bool gameplay_fov(float& out)const{
        return scalar("GET_GAMEPLAY_CAM_FOV",{},out,0.f,180.f)&&out>0;
    }
    bool camera_exists(int camera)const{
        return camera!=-1&&check("DOES_CAM_EXIST",{uint32_t(camera)})==1;
    }
    bool camera_fov(int camera,float& out)const{
        return camera_exists(camera)&&scalar("GET_CAM_FOV",{uint32_t(camera)},out,0.f,180.f)&&out>0;
    }
    bool set_camera_fov(int camera,float degrees)const{
        return degrees>0&&degrees<180&&camera_exists(camera)&&
            call("SET_CAM_FOV",{uint32_t(camera),shvi_f2u(degrees)});
    }
    // Native rotations are radians on 1.0.2.1. Return degrees at the
    // public pose boundary to match shvi_camera_pose_v1.
    bool gameplay_pose(int order,Point& position,Point& rotation,float& degrees)const{
        if(order<0||order>5)return false;
        Point p{},r{};
        float f{};
        if(!pointResult("GET_GAMEPLAY_CAM_COORD",{},p)||
           !pointResult("GET_GAMEPLAY_CAM_ROT",{uint32_t(order)},r)||!gameplay_fov(f))return false;
        constexpr float toDegrees=57.29577951308232f;
        position=p;rotation={r.x*toDegrees,r.y*toDegrees,r.z*toDegrees};degrees=f;
        return true;
    }
    // Low-level native adapters below retain engine-space rotation radians.
    // Prefer the host lease for ownership-aware camera changes.
    bool create_camera(uint32_t type,Point position,Point rotation,float fov,bool active,
                       int order,int& out)const{
        U value{};
        if(!type||!finite(position)||!finite(rotation)||!(fov>0&&fov<180)||
           !call("CREATE_CAMERA_WITH_PARAMS",{type,xy(position),shvi_f2u(position.z),
            xy(rotation),shvi_f2u(rotation.z),shvi_f2u(fov),U(active),uint32_t(order)},&value))return false;
        const auto handle=int32_t(uint32_t(value));
        if(handle==-1)return false;
        out=handle;
        return true;
    }
    bool set_camera_position(int cam,Point p,bool flag)const{
        return finite(p)&&camera_exists(cam)&&
            call("SET_CAM_COORD",{uint32_t(cam),xy(p),shvi_f2u(p.z),U(flag)});
    }
    bool set_camera_rotation(int cam,Point p,int order,bool flag)const{
        return finite(p)&&camera_exists(cam)&&
            call("SET_CAM_ROT",{uint32_t(cam),xy(p),shvi_f2u(p.z),uint32_t(order),U(flag)});
    }
    bool activate_camera(int cam,bool active)const{
        return camera_exists(cam)&&call("SET_CAM_ACTIVE",{uint32_t(cam),U(active)});
    }
    bool render_cameras(bool enable,bool ease,int millis,bool flag1,bool flag2,int mode)const{
        return millis>=0&&call("RENDER_SCRIPT_CAMS",
            {U(enable),U(ease),uint32_t(millis),U(flag1),U(flag2),uint32_t(mode)});
    }
    bool destroy_camera(int cam,bool flag)const{
        return camera_exists(cam)&&call("DESTROY_CAM",{uint32_t(cam),U(flag)});
    }
    // Player indices, ped references and input controls are distinct types
    // in the VM. No automatic input replay or persistent tick registration.
    bool move_rate(shvi_entity_ref ped,float rate)const{
        return (ped.lo|ped.hi)&&std::isfinite(rate)&&rate>=0&&
            call("SET_PED_MOVE_RATE_OVERRIDE",{ped.lo,ped.hi,shvi_f2u(rate)});
    }
    bool desired_blend(shvi_entity_ref ped,float& out)const{
        U value{};
        if(!(ped.lo|ped.hi)||!call("GET_PED_DESIRED_MOVE_BLEND_RATIO",{ped.lo,ped.hi},&value)||
           !std::isfinite(shvi_u2f(value)))return false;
        out=shvi_u2f(value);
        return true;
    }
    bool set_desired_blend(shvi_entity_ref ped,float ratio)const{
        return (ped.lo|ped.hi)&&std::isfinite(ratio)&&ratio>=0&&
            call("SET_PED_DESIRED_MOVE_BLEND_RATIO",{ped.lo,ped.hi,shvi_f2u(ratio)});
    }
    bool keep_task(shvi_entity_ref ped,bool keep)const{
        return (ped.lo|ped.hi)&&call("SET_PED_KEEP_TASK",{ped.lo,ped.hi,U(keep)});
    }
    bool simulate_gait(int player,float gait,int mode,float value,bool flag1,bool flag2)const{
        return player>=0&&std::isfinite(gait)&&std::isfinite(value)&&
            call("SIMULATE_PLAYER_INPUT_GAIT",{uint32_t(player),shvi_f2u(gait),uint32_t(mode),
                 shvi_f2u(value),U(flag1),U(flag2)});
    }
    int next_control(int group,uint32_t control,float value)const{
        if(group<0||!control||!(value>=-1&&value<=1))return -1;
        return check("SET_CONTROL_VALUE_NEXT_FRAME",{uint32_t(group),control,shvi_f2u(value)});
    }
    // Return dispatch only. This one-shot native can return zero on success.
    bool burst(uint32_t asset,uint32_t effect,float x,float y,float z,float scale)const{
        if(!asset||!effect||!(std::abs(x)<30000&&std::abs(y)<30000&&std::abs(z)<8000&&scale>0&&scale<=4))return false;
        if(check("HAS_NAMED_PTFX_ASSET_LOADED",{asset})!=1||
           api->native_exists(shvi_engine_hash("_0xAEF262DAD70A4BA1"))!=1||
           !call("USE_PARTICLE_FX_ASSET",{asset}))return false;
        return call("_0xAEF262DAD70A4BA1",{effect,shvi_f2u(x)|(shvi_f2u(y)<<32),shvi_f2u(z),0,0,shvi_f2u(scale),0,0,0,0,0});
    }
};
}
