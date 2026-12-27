// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "plugin_cost.h"
#include <windows.h>
#include <shvi/toolkit.h>
#include <algorithm>
#include <array>
#include <climits>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

namespace shvi {
// Messages are copied. Dispatch is serialized with plugin unload and the
// calling thread never holds a queue lock across an external callback.
class PluginMessages {
    struct Listener {
        int id;
        void* owner;
        std::string topic;
        shvi_message_fn fn;
        void* user;
        cost::Ticket meter;
    };
    struct Message { std::string topic, text; int lastId; };
    std::mutex mutex_;
    std::vector<Listener> listeners_;
    std::deque<Message> queue_;
    int serial_=0;
    static bool Topic(const char* name){
        if(!name||!*name||strnlen_s(name,96)>=96)return false;
        for(const char* s=name;*s;++s)
            if(!((*s>='a'&&*s<='z')||(*s>='A'&&*s<='Z')||(*s>='0'&&*s<='9')||
                *s=='.'||*s=='_'||*s=='-'||*s==':'))return false;
        return true;
    }
    static bool Invoke(shvi_message_fn fn,const char* topic,const char* body,void* user){
        __try { fn(topic,body,user);return true; }
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
public:
    int Subscribe(void* owner,const char* topic,shvi_message_fn fn,void* user){
        if(!owner||!fn||!topic||(!Topic(topic)&&std::strcmp(topic,"*")))return 0;
        std::lock_guard lock(mutex_);
        if(serial_==INT_MAX||listeners_.size()>=128)return 0;
        listeners_.push_back({++serial_,owner,topic,fn,user,cost::bind(owner)});
        return serial_;
    }
    int Unsubscribe(int id){
        std::lock_guard lock(mutex_);
        return std::erase_if(listeners_,[id](auto& l){return l.id==id;})!=0;
    }
    void RemoveOwner(void* owner){
        std::lock_guard lock(mutex_);
        std::erase_if(listeners_,[owner](auto& l){return l.owner==owner;});
    }
    int Emit(const char* topic,const char* text){
        if(!Topic(topic)||!text)return 0;
        const auto len=strnlen_s(text,32769);
        if(len>32768||(len&&!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text,int(len),nullptr,0)))return 0;
        std::lock_guard lock(mutex_);
        if(queue_.size()>=64)return 0;
        if(!listeners_.empty())queue_.push_back({topic,text,serial_});
        return 1;
    }
    void Drain(void(*after)()){
        size_t count;
        {std::lock_guard lock(mutex_);count=(std::min)(queue_.size(),size_t{8});}
        while(count--){
            Message msg;
            std::array<int,128> active{};
            size_t n=0;
            {
                std::lock_guard lock(mutex_);
                msg=std::move(queue_.front());queue_.pop_front();
                for(auto& l:listeners_)if(l.id<=msg.lastId&&(l.topic=="*"||l.topic==msg.topic))active[n++]=l.id;
            }
            for(size_t i=0;i<n;++i){
                cost::Ticket meter;
                shvi_message_fn fn=nullptr;
                void* ctx=nullptr;
                {
                    std::lock_guard lock(mutex_);
                    for(auto& l:listeners_)if(l.id==active[i]){fn=l.fn;ctx=l.user;meter=l.meter;break;}
                }
                if(!fn)continue;
                cost::Slice visit(meter);
                const bool ok=Invoke(fn,msg.topic.c_str(),msg.text.c_str(),ctx);visit.finish();
                if(!ok)Unsubscribe(active[i]);
                if(after)after();
            }
        }
    }
};
} // namespace shvi
