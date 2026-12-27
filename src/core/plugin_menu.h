// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "plugin_cost.h"
#include <windows.h>
#include <shvi/menu.h>
#include <algorithm>
#include <climits>
#include <cstring>
#include <mutex>
#include <vector>
#include <deque>
#include <string>

namespace shvi {
class PluginMenu {
    struct Item { shvi_menu_item spec; std::string label,options; };
    struct Page { int id; void* owner; std::string name; std::vector<Item> items; cost::Ticket meter; };
    struct Action {int id,index,value;};
    std::vector<Page> pages_;
    std::deque<Action> queue_;
    std::mutex lock_;
    uint32_t revision_=1;
    int last_=0,open_=0;
    Page* find(int id){for(auto& p:pages_)if(p.id==id)return &p;return nullptr;}
    Item* get(int id,int i){
        auto* p=find(id);
        return p&&i>=0&&size_t(i)<p->items.size()?&p->items[i]:nullptr;
    }
    static bool text(const char* s,int cap){
        if(!s||!*s)return false;
        auto n=strnlen_s(s,size_t(cap)+1);
        return n<=size_t(cap)&&MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s,int(n),nullptr,0)>0;
    }
    static bool copy(const std::string& s,char* buf,int cap){
        if(!buf||cap<=0||s.size()>=size_t(cap))return false;
        std::memcpy(buf,s.c_str(),s.size()+1);return true;
    }
    static bool valueOK(const shvi_menu_item& s,int v){
        return v>=s.minimum&&v<=s.maximum&&s.step>0&&(int64_t(v)-s.minimum)%s.step==0;
    }
    static bool invoke(shvi_menu_fn f,Action a,void* ctx){
        __try{ f(a.id,a.index,a.value,ctx);return true; }
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    void remove(int id){
        if(open_==id)open_=0;
        std::erase_if(queue_,[=](auto& a){return a.id==id;});
        std::erase_if(pages_,[=](auto& p){return p.id==id;});++revision_;
    }
public:
    int Add(void* owner,const char* label){
        std::lock_guard guard(lock_);
        if(!owner||!text(label,128)||last_==INT_MAX||pages_.size()>=128)return 0;
        pages_.push_back({++last_,owner,label,{},cost::bind(owner)});++revision_;return last_;
    }
    void* Owner(int id){std::lock_guard guard(lock_);auto p=find(id);return p?p->owner:nullptr;}
    int Append(int id,const shvi_menu_item* arg){
        std::lock_guard guard(lock_);
        auto* p=find(id);
        if(!p||p->items.size()>=256||!arg||arg->size<sizeof(*arg)||!text(arg->label,192))return -1;
        auto s=*arg;std::string options;
        if(s.kind<SHVI_ACTION||s.kind>SHVI_INFO)return -1;
        if(s.kind==SHVI_LINK){
            auto target=find(s.link);
            if(!target||target==p||target->owner!=p->owner)return -1;
        }
        if(s.kind==SHVI_TOGGLE){s.minimum=0;s.maximum=1;s.step=1;}
        if(s.kind==SHVI_CHOICE){
            if(!text(s.options,2048))return -1;
            options=s.options;
            if(options.front()=='\n'||options.back()=='\n'||options.find("\n\n")!=std::string::npos)return -1;
            s.minimum=0;s.maximum=int(std::count(options.begin(),options.end(),'\n'));s.step=1;
        }
        if(s.kind>=SHVI_TOGGLE&&s.kind<=SHVI_SLIDER){
            if(!valueOK(s,s.value)||!valueOK(s,s.maximum))return -1;
        }else s.value=0;
        if(s.kind==SHVI_ACTION&&!s.callback)return -1;
        if(s.kind>=SHVI_LINK)s.callback=nullptr;
        s.label=s.options=nullptr;s.size=sizeof(s);
        p->items.push_back({s,arg->label,std::move(options)});++revision_;
        return int(p->items.size())-1;
    }
    int Set(int id,int index,int value,bool use){
        std::lock_guard guard(lock_);
        auto i=get(id,index);if(!i)return 0;
        auto& s=i->spec;
        if(s.kind==SHVI_INFO)return 0;
        if(s.kind==SHVI_LINK){if(!use||!find(s.link))return 0;open_=s.link;return 1;}
        if(s.kind==SHVI_ACTION){if(!use)return 0;value=0;}
        else if(!valueOK(s,value))return 0;
        if(use&&s.callback){
            if(queue_.size()>=128)return 0;
            queue_.push_back({id,index,value});
        }
        if(s.value!=value){s.value=value;++revision_;}
        return 1;
    }
    int Open(int id){std::lock_guard guard(lock_);if(!find(id))return 0;open_=id;return 1;}
    int Take(){std::lock_guard guard(lock_);int id=open_;open_=0;return id;}
    uint32_t Version(){std::lock_guard guard(lock_);return revision_;}
    int List(int* ids,int cap){
        std::lock_guard guard(lock_);
        if(!ids)return int(pages_.size());
        int n=0;for(auto& p:pages_){if(n>=cap)break;ids[n++]=p.id;}return n;
    }
    int Describe(int id,char* label,int cap){
        std::lock_guard guard(lock_);auto p=find(id);
        return p&&copy(p->name,label,cap)?int(p->items.size()):-1;
    }
    int Read(int id,int index,shvi_menu_item* out,char* label,int cap,char* options,int len){
        std::lock_guard guard(lock_);auto i=get(id,index);
        if(!i||!out||out->size<sizeof(*out)||!copy(i->label,label,cap)||!copy(i->options,options,len))return 0;
        *out=i->spec;out->callback=nullptr;out->context=nullptr;out->label=label;out->options=options;return 1;
    }
    void RemoveOwner(void* owner){
        std::lock_guard guard(lock_);
        for(size_t i=pages_.size();i--;)if(pages_[i].owner==owner)remove(pages_[i].id);
    }
    void Drain(void(*after)()){
        size_t n;
        {std::lock_guard guard(lock_);n=(std::min)(size_t(16),queue_.size());}
        while(n--){
            cost::Ticket meter;
            Action a{};shvi_menu_fn fn=nullptr;void* ctx=nullptr;
            {std::lock_guard guard(lock_);
             if(queue_.empty())break;
             a=queue_.front();queue_.pop_front();
             if(auto i=get(a.id,a.index)){fn=i->spec.callback;ctx=i->spec.context;meter=find(a.id)->meter;}}
            if(!fn)continue;
            cost::Slice visit(meter);
            const bool ok=invoke(fn,a,ctx);visit.finish();
            if(!ok){std::lock_guard guard(lock_);remove(a.id);}
            if(after)after();
        }
    }
};
}
