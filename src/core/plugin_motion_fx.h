// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atomic>
#include <array>
#include <cmath>
#include <cstdint>
#include <climits>
#include <shvi/motion_fx.h>
#include <shvi/bone.h>
#include <shvi/motion_fx_diag.h>

namespace shvi {
// VI bool returns occupy one byte. Upper bytes of a result cell are
// unspecified. Reject invalid low bytes instead of treating them as a
// negative existence test (which would incorrectly retire an active FX).
inline constexpr int motionFxFlag(std::uint64_t word) noexcept {
    const auto flag=static_cast<std::uint8_t>(word);
    return flag<=1?int(flag):-1;
}
// Slots, engine handles and token generation belong to the game tick. Only
// owner invalidation can cross threads. It cannot touch the engine or wait on it.
class PluginMotionFx {
    using U=std::uint64_t;
    using V=shvi_fx_vec3_v1;
    static constexpr uint32_t coreAsset=0xC27BFEA1u;
    struct Slot {
        std::atomic<void*> owner{},observer{},previousOwner{};
        shvi_fx_token_v1 previous{};
        shvi_fx_cleanup_v1 cleanup{},previousCleanup{};
        shvi_fx_token_v1 parameters()const{
            shvi_fx_token_v1 v{};
            v.size=sizeof(v);v.token=token;v.asset=asset;v.effect=effect;
            v.entity=entity;v.bone=bone;v.position=position;v.rotation=angles;v.scale=scale;
            v.kind=bone>=0?SHVI_FX_ON_BONE:((entity.lo||entity.hi)?SHVI_FX_ON_ENTITY:SHVI_FX_AT_COORD);
            v.exists=v.entity_exists=-1;
            return v;
        }
        void gone(){
            previousOwner.store(nullptr);
            previous=parameters();
            previousCleanup=cleanup;
            previousCleanup.state=SHVI_FX_ABSENT;
            previousCleanup.token=token;
            previous.state=SHVI_FX_ABSENT;
            auto* prior=observer.load();
            previousOwner.store(prior);
            if(observer.exchange(nullptr)!=prior)previousOwner.store(nullptr);
            forget();
        }
        int token{},handle{};
        std::uint32_t effect{},asset{};
        shvi_entity_ref entity{};
        int bone{-1};
        V position{},angles{};
        U deadline{},retiredAt{},nextRead{};
        bool submitted{},isolated{};
        float scale{};
        bool retiring{};
        void forget() {
            owner.store(nullptr);token=handle=0;retiring=submitted=isolated=false;
            retiredAt=nextRead=0;
            cleanup={};
        }
    };
    std::array<Slot,192> slots{};
    unsigned serial{},readCursor{},isolatedCursor{};
    static constexpr unsigned limit=12;
    template<class Engine> static int reject(Engine& e,uint32_t reason){
        if constexpr(requires{e.reject(reason);})e.reject(reason);
        return 0;
    }
    template<class Engine> bool admit(Engine& e,int token,Slot* slot,unsigned count)const{
        if(token)reject(e,SHVI_FXD_TOKEN);
        else if(!slot)reject(e,SHVI_FXD_POOL);
        else if(count>=limit)reject(e,SHVI_FXD_LIMIT);
        else if(serial>=INT_MAX)reject(e,SHVI_FXD_SERIAL);
        else if(!e.ownerTick())reject(e,SHVI_FXD_OWNER);
        else return true;
        return false;
    }
    // Keep only an observation record. Never stop, update or hand out
    // this numeric handle while its last generation remains ambiguous.
    static void isolate(Slot& s,U now){
        s.owner.store(nullptr);
        s.retiring=s.isolated=true;
        s.nextRead=now+500;
        s.cleanup.isolated_ms=now;
    }
    template<class Engine> bool uniqueHandle(Engine& e,int h){
        for(auto& other:slots){
            if(!other.token||other.handle!=h)continue;
            // A second start returned the number of a live or retiring
            // loop. Neither generation may mutate it from this point on.
            if(!other.isolated){
                isolate(other,e.now());
                if constexpr(requires{e.collision(h);})e.collision(h);
            }
            return false;
        }
        return true;
    }
    template<class Engine> static int close(Slot& s,Engine& e) {
        s.retiring=true;
        // A late owner tick must never fire another stop against a handle
        // which was already submitted for removal in a previous callback.
        auto& d=s.cleanup;
        if(!d.first_request_ms)d.first_request_ms=e.now();
        if((s.isolated||s.submitted)&&e.now()<s.nextRead)return 0;
        if(!e.ownerTick()){if(d.owner_waits<UINT32_MAX)++d.owner_waits;return 0;}
        const int present=e.exists(s.handle);
        d.last_exists=present;d.last_check_ms=e.now();
        if(d.readbacks<UINT32_MAX)++d.readbacks;
        if(present==0){
            d.confirmed_ms=e.now();
            if(s.isolated){
                if constexpr(requires{e.recovered(s.handle);})e.recovered(s.handle);
            }
            if(s.submitted)e.confirmed(s.handle);
            s.gone();return 1;
        }
        if(s.isolated){
            s.nextRead=e.now()+500;
            return 0;
        }
        if(s.submitted){
            const U now=e.now();
            if(now-s.retiredAt>=1500){
                isolate(s,now);
                e.unconfirmed(s.handle);
            }else{
                const U gap=now-s.retiredAt<250?32:100;
                s.nextRead=now+gap<s.retiredAt+1500?now+gap:s.retiredAt+1500;
            }
            return 0;
        }
        if(present!=1)return 0;
        if(!e.remove(s.handle)){
            // If dispatch faulted the engine may already have acted. Never
            // replay that removal, even if the same handle is still visible.
            if constexpr(requires{e.removalUncertain();})
                if(e.removalUncertain())isolate(s,e.now());
            return 0;
        }
        s.submitted=true;s.retiredAt=e.now();
        d.submitted_ms=s.retiredAt;
        return 1;
    }
public:
    // Read-only accounting. Quarantine retains its global record but
    // clears the charge owner. Submitted removals still consume quota.
    void capacity(void* owner,U now,shvi_fx_diag_v1& out)const{
        out.limit=limit;
        out.charged=out.active=out.pending=out.remove_sent=out.isolated=out.global_free=0;
        for(const auto& s:slots){
            if(!s.token){++out.global_free;continue;}
            if(s.isolated&&s.observer.load()==owner)++out.isolated;
            if(s.owner.load()!=owner)continue;
            ++out.charged;
            if(s.retiring||s.deadline<=now){
                ++out.pending;
                if(s.submitted)++out.remove_sent;
            }else ++out.active;
        }
        out.available=out.charged<limit?limit-out.charged:0;
        if(out.available>out.global_free)out.available=out.global_free;
        if(out.available>unsigned(INT_MAX)-serial)out.available=unsigned(INT_MAX)-serial;
    }
    // Called under the script turn only. Numeric handles no longer carry
    // identity after teardown. Preserve serial so cached tokens stay invalid.
    void abandonSession(){
        for(auto& s:slots){
            s.previousOwner.store(nullptr);s.observer.store(nullptr);s.previous={};
            if(s.token)s.forget();
        }
    }
    void RemoveOwner(void* owner){
        if(!owner)return;
        for(auto& s:slots){
            auto* expected=owner;
            s.owner.compare_exchange_strong(expected,nullptr);
            expected=owner;s.observer.compare_exchange_strong(expected,nullptr);
            expected=owner;s.previousOwner.compare_exchange_strong(expected,nullptr);
        }
    }
    template<class Engine> int status(Engine& e,void* owner,int token){
        if(!owner||token<=0)return SHVI_FX_UNKNOWN;
        for(auto& s:slots){
            if(s.previous.token==token&&s.previousOwner.load()==owner)return SHVI_FX_ABSENT;
            if(s.token!=token||s.observer.load()!=owner)continue;
            if(s.isolated)return SHVI_FX_ISOLATED;
            if(s.submitted)return SHVI_FX_REMOVE_SENT;
            if(s.retiring||s.deadline<=e.now())return SHVI_FX_RETIRING;
            const int present=e.exists(s.handle);
            if(present==0){s.gone();return SHVI_FX_ABSENT;}
            if(present!=1)return SHVI_FX_UNKNOWN;
            if((s.entity.lo||s.entity.hi)&&!e.live(s.entity))return SHVI_FX_UNKNOWN;
            return SHVI_FX_LIVE;
        }
        return SHVI_FX_UNKNOWN;
    }
    // This path never calls status(): a negative read there retires a slot.
    // The observer remains authorized to inspect an isolated record, but
    // only a live charge owner can cause native reads for that record.
    template<class Engine,class Eligible>
    bool inspect(const Engine& e,void* owner,int token,Eligible eligible,shvi_fx_token_v1& out)const{
        if(!owner||token<=0)return false;
        for(const auto& s:slots){
            if(s.previous.token==token&&s.previousOwner.load()==owner){
                out=s.previous;
                return s.previousOwner.load()==owner;
            }
            if(s.token!=token||s.observer.load()!=owner)continue;
            out=s.parameters();
            auto matches=[&](){return s.token==token&&s.observer.load()==owner;};
            auto active=[&](){return !s.retiring&&!s.submitted&&!s.isolated&&s.deadline>e.now()&&
                eligible()&&matches()&&s.owner.load()==owner&&s.deadline>e.now();};
            if(active()){
                const bool attached=(s.entity.lo|s.entity.hi)!=0;
                if(attached)out.entity_exists=e.entityExists(s.entity);
                if(active())out.exists=e.exists(s.handle);
                if(!active())out.exists=out.entity_exists=-1;
            }
            if(!matches())return false;
            const U now=e.now();
            if(s.isolated)out.state=SHVI_FX_ISOLATED;
            else if(s.submitted)out.state=SHVI_FX_REMOVE_SENT;
            else if(s.retiring||s.deadline<=now)out.state=SHVI_FX_RETIRING;
            else{
                out.remaining_ms=static_cast<uint32_t>(s.deadline-now);
                if(out.exists==0)out.state=SHVI_FX_ABSENT;
                else out.state=out.exists==1&&(out.kind==SHVI_FX_AT_COORD||out.entity_exists==1)
                        ?SHVI_FX_LIVE:SHVI_FX_UNKNOWN;
            }
            if(s.retiring||s.submitted||s.isolated||s.deadline<=now)out.exists=out.entity_exists=-1;
            return matches()&&(s.isolated||s.owner.load()==owner);
        }
        return false;
    }
    bool cleanupInfo(void* owner,int token,U now,shvi_fx_cleanup_v1& out)const{
        if(!owner||token<=0)return false;
        for(const auto& s:slots){
            if(s.previous.token==token&&s.previousOwner.load()==owner){
                out=s.previousCleanup;
                out.size=sizeof(out);
                if(!out.readbacks)out.last_exists=-1;
                return s.previousOwner.load()==owner;
            }
            if(s.token!=token||s.observer.load()!=owner)continue;
            out=s.cleanup;out.size=sizeof(out);out.token=token;
            if(!out.readbacks)out.last_exists=-1;
            out.state=s.isolated?SHVI_FX_ISOLATED:s.submitted?SHVI_FX_REMOVE_SENT:
                s.retiring||s.deadline<=now?SHVI_FX_RETIRING:SHVI_FX_UNKNOWN;
            return s.observer.load()==owner;
        }
        return false;
    }
    template<class Engine,class Known> void reap(Engine& e,U now,Known known){
        // Preserve urgent stops. Readback and quarantine have independent
        // rotating budgets, so a long stall cannot unleash 192 old probes.
        const U observed=e.now();
        auto sweep=[&](unsigned& cursor,unsigned budget,bool isolated){
            for(unsigned n=0;n<slots.size()&&budget;++n){
                auto& s=slots[cursor];
                cursor=(cursor+1)%unsigned(slots.size());
                if(!s.token||s.isolated!=isolated||(!isolated&&!s.submitted)||observed<s.nextRead)continue;
                --budget;
                close(s,e);
            }
        };
        sweep(readCursor,12,false);
        sweep(isolatedCursor,4,true);
        for(auto& s:slots){
            if(!s.token||s.isolated||s.submitted)continue;
            auto* owner=s.owner.load();
            if(s.retiring||!owner||s.deadline<=now||!known(owner))close(s,e);
        }
    }
    template<class Engine> int stop(Engine& e,void* owner,int token){
        if(owner && token>0)
            for(auto& s:slots)if(s.token==token && s.owner.load()==owner&&!s.retiring)return close(s,e);
        return 0;
    }
    template<class Engine> int emit(Engine& e,void* owner,U now,int token,std::uint32_t effect,
                                    float x,float y,float z,float scale,std::uint32_t ttl){
        if(!owner||token<0||!effect||!ttl||ttl>600||
           !(std::abs(x)<30000 && std::abs(y)<30000 && std::abs(z)<8000 && scale>0 && scale<=10))return reject(e,SHVI_FXD_INVALID);
        Slot* freeSlot=nullptr;
        unsigned count=0;
        for(auto& s:slots){
            if(!s.token){if(!freeSlot)freeSlot=&s;continue;}
            if(s.owner.load()!=owner)continue;
            ++count;
            if(s.token!=token)continue;
            if(s.retiring)return reject(e,SHVI_FXD_RETIRING);
            if(s.effect!=effect||s.asset!=coreAsset||s.entity.lo||s.entity.hi)return reject(e,SHVI_FXD_MISMATCH);
            if(now>=s.deadline){close(s,e);return reject(e,SHVI_FXD_EXPIRED);}
            if(!e.loaded())return reject(e,SHVI_FXD_ASSET_UNKNOWN);
            int present=e.exists(s.handle);
            if(!present)s.gone();
            if(present<=0)return reject(e,present?SHVI_FXD_EXISTENCE_UNKNOWN:SHVI_FXD_ABSENT);
            bool moved=false;
            if constexpr(requires{e.position(s.handle,V{},V{},scale,true);})
                moved=e.position(s.handle,{x,y,z},s.angles,scale,s.scale!=scale);
            else moved=e.move(s.handle,x,y,z,scale,s.scale!=scale);
            if(!moved){close(s,e);return reject(e,SHVI_FXD_UPDATE_FAILED);}
            s.position={x,y,z};
            s.scale=scale;s.deadline=now+ttl;
            return s.token;
        }
        if(!admit(e,token,freeSlot,count))return 0;
        if(!e.loaded())return reject(e,SHVI_FXD_ASSET_UNKNOWN);
        int h=e.create(effect,x,y,z,scale);
        if(h<=0)return reject(e,SHVI_FXD_START_REJECTED);
        if(!uniqueHandle(e,h))return reject(e,SHVI_FXD_AMBIGUOUS);
        auto& s=*freeSlot;
        s.asset=coreAsset;s.entity={};s.bone=-1;s.position={x,y,z};s.angles={};
        s.handle=h;s.effect=effect;s.token=static_cast<int>(++serial);
        s.scale=scale;s.deadline=now+ttl;s.observer.store(owner);s.owner.store(owner);
        return s.token;
    }
    static bool validAngles(V v){
        return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z);
    }
    template<class Engine> int place(Engine& e,void* owner,U now,int token,uint32_t asset,
                uint32_t effect,shvi_entity_ref entity,int bone,V p,V r,float scale,uint32_t ttl){
        const bool attached=(entity.lo|entity.hi)!=0;
        if(!owner||token<0||!asset||!effect||ttl<1||ttl>600||!validAngles(r)||
           (bone!=-1&&(!attached||!shvi_bone_index_valid(uint32_t(bone))))||
           !(std::abs(p.x)<30000&&std::abs(p.y)<30000&&std::abs(p.z)<8000&&scale>0&&scale<=10))return reject(e,SHVI_FXD_INVALID);
        Slot* slot=nullptr;
        unsigned count=0;
        for(auto& s:slots){
            if(!s.token){if(!slot)slot=&s;continue;}
            if(s.owner.load()!=owner)continue;
            ++count;
            if(s.token!=token)continue;
            if(s.retiring)return reject(e,SHVI_FXD_RETIRING);
            if(s.asset!=asset||s.effect!=effect||s.bone!=bone||
               s.entity.lo!=entity.lo||s.entity.hi!=entity.hi)return reject(e,SHVI_FXD_MISMATCH);
            if(now>=s.deadline){close(s,e);return reject(e,SHVI_FXD_EXPIRED);}
            if(!e.assetLoaded(asset))return reject(e,SHVI_FXD_ASSET_UNKNOWN);
            const int present=e.exists(s.handle);
            if(!present)s.gone();
            if(present!=1)return reject(e,present?SHVI_FXD_EXISTENCE_UNKNOWN:SHVI_FXD_ABSENT);
            if(attached&&!e.live(entity)){close(s,e);return reject(e,SHVI_FXD_ENTITY);}
            if(!e.position(s.handle,p,r,scale,s.scale!=scale)){
                close(s,e);return reject(e,SHVI_FXD_UPDATE_FAILED);
            }
            s.position=p;s.angles=r;s.scale=scale;s.deadline=now+ttl;
            return token;
        }
        if(!admit(e,token,slot,count))return 0;
        if(!e.assetLoaded(asset))return reject(e,SHVI_FXD_ASSET_UNKNOWN);
        if(attached&&!e.live(entity))return reject(e,SHVI_FXD_ENTITY);
        const int handle=e.start(asset,effect,entity,bone,p,r,scale);
        if(handle<=0)return reject(e,SHVI_FXD_START_REJECTED);
        if(!uniqueHandle(e,handle))return reject(e,SHVI_FXD_AMBIGUOUS);
        slot->asset=asset;slot->effect=effect;slot->entity=entity;slot->bone=bone;
        slot->position=p;slot->angles=r;slot->handle=handle;slot->scale=scale;
        slot->token=static_cast<int>(++serial);slot->deadline=now+ttl;slot->observer.store(owner);slot->owner.store(owner);
        return slot->token;
    }
    enum class Style { Rotation, Colour, Alpha };
    template<class Engine> int style(Engine& e,void* owner,U now,int token,Style kind,V v){
        if(!owner||token<=0||!validAngles(v))return 0;
        if(kind!=Style::Rotation&&!(v.x>=0&&v.x<=1&&v.y>=0&&v.y<=1&&v.z>=0&&v.z<=1))return 0;
        for(auto& s:slots){
            if(s.token!=token||s.owner.load()!=owner||s.retiring||now>=s.deadline)continue;
            const int present=e.exists(s.handle);
            if(!present)s.gone();
            if(present!=1)return 0;
            if((s.entity.lo||s.entity.hi)&&!e.live(s.entity))return 0;
            if(kind==Style::Colour)return e.colour(s.handle,v);
            if(kind==Style::Alpha)return e.alpha(s.handle,v.x);
            if(!e.position(s.handle,s.position,v,s.scale,false))return 0;
            s.angles=v;
            return 1;
        }
        return 0;
    }
};
} // namespace shvi
