// SPDX-License-Identifier: GPL-3.0-or-later
// Independent renderer only. Record owned commands, never plug-in pointers or D3D resources.
// A script yield ends its recording in ResetDispatch. Workers never touch the script back buffer.
static void* canvasOwner(void*);
namespace vice_layers {
using Item=draw::Item;
using Frame=draw::Frame;
constexpr size_t maxLayers=1024, maxCalls=65536;
struct Ref {
    size_t at{};
    int id{};
    float dx{},dy{};
    bool operator==(const Ref&) const=default;
};
struct Batch {
    Frame items;
    std::vector<Ref> refs;
    bool operator==(const Batch& b) const{
        if(refs!=b.refs||items.size()!=b.items.size())return false;
        for(size_t i=0;i<items.size();++i){
            const auto& here=items[i];const auto& other=b.items[i];
            // Grid buffers are immutable copies. Equal bytes at a new address
            // must not invalidate an otherwise identical layer.
            if(here.kind==Item::Kind::MaskPush&&other.kind==here.kind&&here.mask&&other.mask){
                if(here.w!=other.w||here.h!=other.h||*here.mask!=*other.mask)return false;
            }else if(!(here==other))return false;
        }
        return true;
    }
};
struct Layer {
    void* owner{};
    std::shared_ptr<const Batch> committed;
};
struct Draft {
    int id{};
    Batch batch;
    Item::Kind closes[draw::DrawList::maxScopes]{};
    size_t scopes{};
    bool full{};
    bool space(size_t need){
        if(batch.items.size()+batch.refs.size()+scopes+need>maxCalls)full=true;
        return !full;
    }
};
struct Local { uint64_t ticket{}; void* owner{}; };
static thread_local Local local;
static std::mutex mu;
static std::map<int,Layer> layers;
static std::map<uint64_t,Draft> drafts;
static std::vector<Ref> queued;
static int nextId{};
static uint64_t nextTicket{};
static bool enabled(){
    return g&&!g->viceHost&&g->overlayAvailable&&g->guard.Allowed();
}
static bool paint(){
    return local.ticket?enabled():CanDispatch();
}
// Unrecorded worker draws must not touch the live script buffer. Keep one
// short batch per worker/owner pair, with its own clip stack. Queue its first
// position, then close any open scopes at frame publication. Negative group
// keys are private to the snapshot and cannot alias a registered layer.
struct Worker {
    void* owner{};
    uint64_t thread{}, viewport{};
    draw::DrawList list;
    std::vector<Ref> refs;
};
static std::vector<std::unique_ptr<Worker>> workers;
static size_t workerOps{};
static constexpr size_t maxWorkerOps=8192,maxWorkers=128;
static uint64_t workerThread(){
    static std::atomic<uint64_t> nextThread{};
    static thread_local const auto token=++nextThread;
    return token;
}
// Called under mu. If an owner interleaves with another producer, keep only
// an unclosed mask/clip contiguous. Normal draws retain their insertion point.
static Worker* group(void* owner){
    if(!owner||!enabled()||!g_pluginsRun.load()||g->retiring.load()==owner||
       workerOps>=maxWorkerOps)return nullptr;
    const auto thread=workerThread(),at=draw::List().Cursor();
    for(size_t i=workers.size();i>0;--i){
        auto* w=workers[i-1].get();
        if(!w||w->thread!=thread||w->owner!=owner)continue;
        if(w->list.ScopeDepth()||w->list.ClipSuppressed()||
           (!queued.empty()&&queued.back().id==-int(i)&&queued.back().at==at))return w;
        break;
    }
    if(workers.size()>=maxWorkers||queued.size()>=maxCalls)return nullptr;
    auto w=std::make_unique<Worker>();
    w->owner=owner;w->thread=thread;
    workers.push_back(std::move(w));
    try{queued.push_back({at,-int(workers.size()),0,0});}
    catch(...){workers.pop_back();throw;}
    return workers.back().get();
}
template<class View> static uint64_t viewKey(const View& view){
    return (uint64_t(view.generation)<<32)|(uint64_t(view.width)<<16)|view.height;
}
static inline void post(void* owner,Item&& item,uint64_t viewport=0){
    if(!owner||!enabled())return;
    if(local.ticket||CanDispatch()){
        if(local.ticket&&local.owner!=owner)return;
        draw::List().AddShape(std::move(item));return;
    }
    std::lock_guard lock(mu);
    auto* w=group(owner);
    if(!w)return;
    if(viewport){
        if(w->viewport&&w->viewport!=viewport)return;
        w->viewport=viewport;
    }
    ++workerOps;
    w->list.AddShape(std::move(item));
}
// Called by the recorder on the calling thread, with no engine or texture locks held.
static void capture(Item&& it){
    std::lock_guard lock(mu);
    auto pos=drafts.find(local.ticket);
    if(pos==drafts.end()||!enabled())return; // freed, unregistered or latched
    auto& d=pos->second;
    if(it.kind==Item::Kind::ClipPop||it.kind==Item::Kind::MaskPop){
        if(!d.scopes||d.full)return;
        d.batch.items.push_back(std::move(it));
        --d.scopes;
    }else{
        const bool mask=it.kind==Item::Kind::MaskPush;
        const bool push=it.kind==Item::Kind::ClipPush||mask;
        if(!d.space(push?2:1))return; // reserve a matching pop even at the call cap
        d.batch.items.push_back(std::move(it));
        if(push)d.closes[d.scopes++]=mask?Item::Kind::MaskPop:Item::Kind::ClipPop;
    }
}
static void detach(){
    draw::List().RecordTo(nullptr);
    local={};
}
static void finish() noexcept {
    if(!local.ticket)return;
    const auto token=local;
    detach();
    try{
        std::lock_guard lock(mu);
        auto node=drafts.extract(token.ticket);
        if(node.empty()||!enabled())return;
        auto& d=node.mapped();
        auto found=layers.find(d.id);
        if(found==layers.end()||found->second.owner!=token.owner)return;
        while(d.scopes){
            Item pop;pop.kind=d.closes[--d.scopes];
            d.batch.items.push_back(std::move(pop));
        }
        auto& target=found->second.committed;
        if(!target||!(*target==d.batch))target=std::make_shared<const Batch>(std::move(d.batch));
    }catch(...){ /* leave the last complete recording visible */ }
}
static int begin(void* site,int id){
    if(id<0||!enabled())return -1;
    auto* owner=canvasOwner(site);
    if(!owner)return -1;
    std::lock_guard lock(mu);
    if(!enabled()||g->retiring.load()==owner)return -1;
    if(local.ticket){
        if(drafts.contains(local.ticket))return -1;
        detach(); // the previous owner was removed on a different thread
    }
    const bool fresh=id==0;
    if(fresh){
        if(layers.size()>=maxLayers||nextId==INT_MAX)return -1;
        id=++nextId; // an old nested reference cannot attach to another owner's new layer
    }else{
        auto it=layers.find(id);
        if(it==layers.end()||it->second.owner!=owner)return -1;
    }
    if(drafts.size()>=maxLayers||nextTicket==UINT64_MAX)return -1;
    const auto ticket=++nextTicket;
    drafts.try_emplace(ticket).first->second.id=id;
    try{ if(fresh)layers.emplace(id,Layer{owner,{}}); }
    catch(...){drafts.erase(ticket);throw;}
    local={ticket,owner};
    draw::List().RecordTo(capture);
    return id;
}
static void add(void* site,int id,float dx,float dy){
    if(id<=0||!enabled()||!(std::abs(dx)<=1e6f&&std::abs(dy)<=1e6f))return;
    // A free-standing worker placement has no access to the producer's stack.
    if((local.ticket||CanDispatch())&&draw::List().ClipSuppressed())return;
    auto* owner=canvasOwner(site);
    if(!owner)return;
    std::lock_guard lock(mu);
    auto it=layers.find(id);
    if(!enabled()||it==layers.end()||it->second.owner!=owner)return;
    if(local.ticket){
        auto p=drafts.find(local.ticket);
        if(p==drafts.end()||local.owner!=owner||!p->second.space(1))return;
        auto& b=p->second.batch;
        b.refs.push_back({b.items.size(),id,dx,dy});
    }else if(!CanDispatch()){
        auto* w=group(owner);
        if(!w||w->list.ClipSuppressed())return;
        w->refs.push_back({w->list.Pending(),id,dx,dy});++workerOps;
    }else if(g_pluginsRun.load()&&queued.size()<maxCalls){
        // A sequence number is the only producer state worker threads read.
        // A worker queued during publication will be first on the next frame.
        queued.push_back({draw::List().Cursor(),id,dx,dy});
    }
}
static void erase(int id){
    layers.erase(id);
    std::erase_if(drafts,[=](const auto& d){return d.second.id==id;});
    std::erase_if(queued,[=](const Ref& r){return r.id==id;});
}
static void release(void* site,int id){
    auto* owner=canvasOwner(site);
    if(!owner)return;
    std::lock_guard lock(mu);
    auto it=layers.find(id);
    if(it!=layers.end()&&it->second.owner==owner)erase(id);
}
static void removeOwner(void* owner){
    std::lock_guard lock(mu);
    std::erase_if(layers,[=](const auto& p){return p.second.owner==owner;});
    std::erase_if(drafts,[](const auto& d){return !layers.contains(d.second.id);});
    for(auto& w:workers)if(w&&w->owner==owner)w.reset();
    std::erase_if(queued,[](const Ref& r){
        return r.id<0?!workers[size_t(-r.id-1)]:!layers.contains(r.id);
    });
    if(local.ticket&&local.owner==owner)detach();
}
static void reset(bool latch){
    std::lock_guard lock(mu);
    queued.clear();workers.clear();workerOps=0;
    if(latch){
        drafts.clear();
        layers.clear();
        if(local.ticket)detach();
    }
}
static void translate(Item& it,float dx,float dy){
    if(it.kind==Item::Kind::MaskPush||it.kind==Item::Kind::MaskPop)return;
    if(it.kind==Item::Kind::ClipPush&&it.scale<0)return;
    if(it.kind==Item::Kind::Polygon){
        for(size_t n=0;n+1<it.points.size();n+=2){it.points[n]+=dx;it.points[n+1]+=dy;}
    }else if(it.kind!=Item::Kind::ClipPop){
        it.x+=dx;it.y+=dy;
        if(it.kind==Item::Kind::Line){it.w+=dx;it.h+=dy;}
    }
}
struct Scene {
    std::map<int,std::shared_ptr<const Batch>> snapshot;
    Frame result;
    // Limit the work of branching or cyclic references independently of depth.
    // If exhausted discard the entire offending placement, including its clips.
    size_t remaining=4*maxCalls;
    bool expand(const Ref& ref,float x,float y,unsigned depth){
        if(!remaining)return false;
        --remaining;
        auto p=snapshot.find(ref.id);
        if(depth>=4||p==snapshot.end()||!p->second)return true;
        const auto& b=*p->second;
        if(b.items.size()>remaining)return false;
        remaining-=b.items.size();
        x+=ref.dx;y+=ref.dy;
        size_t at=0;
        auto append=[&](size_t end){
            for(;at<end;++at){
                result.push_back(b.items[at]);
                if(x!=0||y!=0)translate(result.back(),x,y);
            }
        };
        for(const auto& child:b.refs){
            append(child.at);
            if(!expand(child,x,y,depth+unsigned(ref.id>0)))return false;
        }
        append(b.items.size());
        return true;
    }
};
// Called once by the ordinary script producer immediately before publishing.
// Take immutable versions under the lock. No registry lock reaches Present.
static bool publish(uint64_t viewport=0) noexcept {
    try{
        Scene scene;
        std::vector<Ref> calls;
        std::vector<std::unique_ptr<Worker>> posted;
        {
            std::lock_guard lock(mu);
            posted.swap(workers);workerOps=0;
            if(queued.empty())return false;
            queued.swap(calls);
            if(!enabled()||!g_pluginsRun.load())return false;
            for(const auto& [id,entry]:layers)scene.snapshot.emplace(id,entry.committed);
        }
        for(size_t k=0;k<posted.size();++k){
            auto& w=posted[k];
            if(!w||(w->viewport&&w->viewport!=viewport))continue;
            w->list.CloseClips();
            auto b=std::make_shared<Batch>();
            b->items=w->list.TakeItems();
            b->refs=std::move(w->refs);
            scene.snapshot.emplace(-int(k+1),std::move(b));
        }
        auto& list=draw::List();
        list.CloseClips();
        const auto& first=calls.front();
        if(!list.Pending()&&calls.size()==1&&first.dx==0&&first.dy==0){
            auto p=scene.snapshot.find(first.id);
            if(p!=scene.snapshot.end()&&p->second&&p->second->refs.empty()){
                // Zero-copy fast path for a complete, unshifted panel.
                list.PublishShared(std::shared_ptr<const Frame>(p->second,&p->second->items));
                return true;
            }
        }
        const auto& ordinary=list.BackItems();
        const size_t beginAt=list.Cursor()-ordinary.size();
        size_t at=0,open=0;
        std::vector<Ref> independent;
        auto place=[&](const Ref& r){
            if(!scene.remaining)return;
            const size_t start=scene.result.size();
            if(!scene.expand(r,0,0,0)){scene.result.resize(start);scene.remaining=0;}
        };
        auto append=[&](size_t pos){
            for(;at<pos;++at){
                const auto kind=ordinary[at].kind;
                scene.result.push_back(ordinary[at]);
                if(kind==Item::Kind::ClipPush||kind==Item::Kind::MaskPush)++open;
                else if((kind==Item::Kind::ClipPop||kind==Item::Kind::MaskPop)&&open&&!--open){
                    for(const auto& r:independent)place(r);
                    independent.clear();
                }
            }
        };
        for(const auto& r:calls){
            append(r.at>beginAt?(std::min)(ordinary.size(),r.at-beginAt):0);
            // A worker may have posted between the producer's begin/end.
            // Place it at the first clean boundary, never under that scope.
            if(r.id<0&&open)independent.push_back(r);
            else place(r);
        }
        append(ordinary.size());
        draw::DrawList::ResolveScopes(scene.result);
        list.PublishShared(std::make_shared<const Frame>(std::move(scene.result)));
        return true;
    }catch(...){return false;} // ordinary frame remains intact
}
}
SHVIX int layerBegin(int id) try{return vice_layers::begin(_ReturnAddress(),id);}catch(...){return -1;}
SHVIX void layerEnd(){vice_layers::finish();}
SHVIX void layerDraw(int id,float dx,float dy) try{vice_layers::add(_ReturnAddress(),id,dx,dy);}catch(...){}
SHVIX void layerFree(int id) try{vice_layers::release(_ReturnAddress(),id);}catch(...){}
