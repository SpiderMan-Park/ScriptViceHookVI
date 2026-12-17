#pragma once
#include "json.h"
#include <shvi/vise_guest.h>
#include <windows.h>
#include <algorithm>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace shvi {

// Per-session event storage. No module address survives a guest generation.
// Only the script thread delivers events or retires a guest. Producers and
// subscription changes may come from any thread.
class GuestEvents {
public:
    struct Message {
        uint32_t sender{};
        bool excludeSelf{};
        std::string name, payload;
        size_t bytes() const { return name.size()+payload.size(); }
    };
    struct Handler {
        uint32_t owner{}, id{};
        void* guest{};
        std::string pattern;
        shvi_vise_event_fn fn{};
        void* user{};
        std::recursive_mutex barrier;
        bool active=true;
    };
    struct Owner {
        uint32_t generation{};
        bool open=false;  // protected by mutex_
        bool retiring=false;
    };
    static bool Text(vise_str_view_t v,size_t limit) {
        return v.data && v.len && v.len<=limit && !std::memchr(v.data,0,v.len) &&
            MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,v.data,static_cast<int>(v.len),nullptr,0)>0;
    }
    static bool Payload(vise_str_view_t v) {
        return !v.len || (Text(v,32768) && json::Parser({v.data,v.len},true).Run(nullptr).has_value());
    }
    void Open(Owner& owner,uint32_t generation) {
        std::lock_guard lock(mutex_);
        owner={generation,true,false};
    }
    void Retire(Owner& owner) {
        std::lock_guard lock(mutex_);
        owner.retiring=true;
    }
    void Close(Owner& owner) {
        std::lock_guard lock(mutex_);
        owner.open=false;
        std::erase_if(pending_,[&](const Message& m){
            if (m.sender!=owner.generation) return false;
            bytes_-=m.bytes();
            return true;
        });
        std::erase_if(handlers_,[&](auto& h){return h->owner==owner.generation;});
    }
    vise_status_t Add(Owner& owner,void* guest,vise_str_view_t name,shvi_vise_event_fn fn,
                      void* user,vise_handle_t& out) {
        auto h=std::make_shared<Handler>();
        h->guest=guest;
        h->pattern.assign(name.data,name.len);
        h->fn=fn;
        h->user=user;
        std::lock_guard lock(mutex_);
        if (!owner.open || owner.retiring || handlers_.size()>=512 || next_==0) return VISE_ERR_UNAVAILABLE;
        if (std::count_if(handlers_.begin(),handlers_.end(),[&](auto& item){
                return item->owner==owner.generation;
            })>=32) return VISE_ERR_UNAVAILABLE;
        h->owner=owner.generation;
        h->id=next_++;
        handlers_.push_back(h);
        out={h->id,owner.generation};
        return VISE_OK;
    }
    vise_status_t Remove(Owner& owner,vise_handle_t handle) {
        std::lock_guard lock(mutex_);
        if (!owner.open || handle.generation!=owner.generation) return VISE_ERR_NOT_FOUND;
        for (auto it=handlers_.begin();it!=handlers_.end();++it) {
            auto h=*it;
            if (h->owner!=handle.generation || h->id!=handle.id) continue;
            // Never wait here. A callback can unsubscribe itself or emit another event.
            std::unique_lock barrier(h->barrier,std::try_to_lock);
            if (!barrier.owns_lock()) return VISE_ERR_UNAVAILABLE;
            h->active=false;
            handlers_.erase(it);
            return VISE_OK;
        }
        return VISE_ERR_NOT_FOUND;
    }
    vise_status_t Queue(Owner& owner,Message&& message) {
        std::lock_guard lock(mutex_);
        const auto length=message.bytes();
        if (!owner.open || owner.retiring || pending_.size()>=256 || bytes_+length>1024*1024)
            return VISE_ERR_UNAVAILABLE;
        pending_.push_back(std::move(message));
        bytes_+=length;
        return VISE_OK;
    }
    template<class F>
    vise_status_t Deliver(const Message& message,F invoke,bool queued=false) {
        if (depth_>=8 || (!queued && !budget_)) return VISE_ERR_UNAVAILABLE;
        std::vector<std::shared_ptr<Handler>> selected;
        {
            std::lock_guard lock(mutex_);
            for (auto& h:handlers_) {
                if (message.excludeSelf && h->owner==message.sender) continue;
                if (h->pattern=="*" || h->pattern==message.name) selected.push_back(h);
            }
        }
        struct Depth {
            unsigned& level;
            explicit Depth(unsigned& d):level(d){ ++level; }
            ~Depth(){ --level; }
        } depth(depth_);
        if (!queued) --budget_;
        for (auto& h:selected) {
            std::lock_guard barrier(h->barrier);
            if (h->active && !invoke(*h,message)) {
                h->active=false;
                std::lock_guard lock(mutex_);
                std::erase(handlers_,h);
            }
        }
        return VISE_OK;
    }
    template<class F>
    void Drain(F invoke) {
        budget_=512;
        std::vector<Message> ready;
        {
            std::lock_guard lock(mutex_);
            ready.swap(pending_);
            bytes_=0;
        }
        for (const auto& message:ready) {
            try { Deliver(message,invoke,true); }
            catch (...) { /* Allocation failure drops only this notification. */ }
        }
    }
private:
    std::mutex mutex_;
    std::vector<std::shared_ptr<Handler>> handlers_;
    std::vector<Message> pending_;
    size_t bytes_{};
    uint32_t next_=1024;
    unsigned depth_{}, budget_=512;
};

} // namespace shvi
