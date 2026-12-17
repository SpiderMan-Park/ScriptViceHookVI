// Exercise the production VISE registration and callback paths with two
// independent guests in the same fixture executable. No OS input is sent.
namespace contract {
const vise_host_api_v1 *a{}, *b{};
const shvi_vise_host_v14 *ta{}, *tb{};
vise_handle_t script{}, cancelled{}, key{}, once{}, watcher{}, bad{}, hud{}, self{};
int exact{}, wildcard{}, faults{}, steps{}, keys{}, frames{}, nested{}, enqueued{}, shutdownEvents{};
DWORD mainId{};
constexpr vise_str_view_t topic{"status",6};
constexpr vise_str_view_t jsonValue{R"({"x":-3.4e+2})",13};

void NativeCheck(const vise_host_api_v1* h,bool allowed) {
    vise_native_ctx_v1 args{};
    args.size=sizeof(args);
    auto rc=h->invoke_native(h->ctx,timerId,&args);
    EXPECT(allowed ? rc==VISE_OK && args.returns[0]==3421 : rc==VISE_ERR_UNAVAILABLE);
}
void VISE_CALL Watch(void*,vise_str_view_t name,vise_str_view_t payload) {
    EXPECT(mainId==GetCurrentThreadId());
    const auto topicName=std::string_view(name.data,name.len);
    if (topicName=="status") {
        ++wildcard;
        EXPECT(payload.len==jsonValue.len && !std::memcmp(payload.data,jsonValue.data,jsonValue.len));
        NativeCheck(b,true);
        NativeCheck(a,false);
        EXPECT(tb->script_wait(b->ctx,0)==VISE_ERR_UNAVAILABLE);
        ApiScriptWait(0);
        EXPECT(shviLastError()==SHVI_E_NOT_READY);
    } else if (topicName=="defer") {
        ++enqueued;
        if (enqueued==1)
            EXPECT(tb->v13.emit_event(b->ctx,{"defer",5},{},SHVI_VISE_DEFERRED)==VISE_OK);
    } else if (topicName=="recurse") {
        const int depth=++nested;
        auto result=tb->v13.emit_event(b->ctx,name,{},0);
        EXPECT(result==(depth>=8 ? VISE_ERR_UNAVAILABLE : VISE_OK));
    } else if (topicName=="burst") {
        int success{};
        for (int i=0;i<520;++i)
            success+=tb->v13.emit_event(b->ctx,{"empty",5},{},SHVI_VISE_EXCLUDE_SELF)==VISE_OK;
        EXPECT(success==512);
    } else if (topicName=="tail") {
        ++shutdownEvents;
    } else EXPECT(false);
}
void VISE_CALL Once(void*,vise_str_view_t,vise_str_view_t) {
    EXPECT(ta->v13.unsubscribe_event(a->ctx,once)==VISE_OK);
    EXPECT(ta->v13.unsubscribe_event(a->ctx,once)==VISE_ERR_NOT_FOUND);
    ++exact;
}
void VISE_CALL Fault(void*,vise_str_view_t,vise_str_view_t) {
    ++faults;
    RaiseException(0xE0000031,0,0,nullptr);
}
void VISE_CALL Input(void*,uint32_t vk,int32_t pressed,uint32_t modifiers) {
    NativeCheck(a,false);
    if (vk==VK_CONTROL) return;
    EXPECT(vk==VK_F8 && pressed);
    constexpr uint32_t expected[]{2,10,0};
    EXPECT(keys<3 && modifiers==expected[keys]);
    if (++keys==3) EXPECT(ta->unregister_key(a->ctx,key)==VISE_OK);
}
void VISE_CALL Paint(void*,const shvi_vise_draw_v1* draw) {
    EXPECT(draw && draw->size==sizeof(*draw));
    NativeCheck(a,false);
    ++frames;
    EXPECT(ta->unregister_hud(a->ctx,hud)==VISE_OK);
}
void VISE_CALL Never(void*) { EXPECT(false); }
void VISE_CALL ExitSelf(void*) {
    EXPECT(ta->unregister_script(a->ctx,self)==VISE_OK);
    ta->script_wait(a->ctx,0);
    EXPECT(false);
}
void VISE_CALL Worker(void*) {
    NativeCheck(a,true);
    EXPECT(ta->script_wait(a->ctx,-1)==VISE_ERR_INVALID_ARG);
    EXPECT(ta->script_wait(a->ctx,60001)==VISE_ERR_INVALID_ARG);
    EXPECT(tb->script_wait(b->ctx,0)==VISE_ERR_UNAVAILABLE);
    EXPECT(ta->v13.emit_event(a->ctx,topic,jsonValue,SHVI_VISE_EXCLUDE_SELF)==VISE_OK);
    EXPECT(wildcard==2 && exact==1 && faults==1);
    NativeCheck(a,true);
    ++steps;
    ApiScriptWait(0);
    NativeCheck(a,true);
    ++steps;
    EXPECT(ta->script_wait(a->ctx,0)==VISE_OK);
    NativeCheck(a,true);
    ++steps;
    ta->script_wait(a->ctx,0);
    EXPECT(false);
}
vise_status_t VISE_CALL First(const vise_host_api_v1* h,vise_plugin_info_v1* info) {
    a=h;
    ta=shvi_vise_guest_v14(a);
    EXPECT(ta && shvi_vise_guest_v13(h) && shvi_vise_guest_v12(h));
    auto shortTable=*h;
    shortTable.size=128;
    EXPECT(!shvi_vise_guest_v14(&shortTable) && shvi_vise_guest_v13(&shortTable));
    int32_t has{};
    for (auto n:{"keyboard","overlay_draw","fibers","events"})
        EXPECT(h->query_capability(h->ctx,{n,std::strlen(n)},&has)==VISE_OK && has);
    EXPECT(ta->v13.subscribe_event(h->ctx,topic,Once,nullptr,&once)==VISE_OK);
    EXPECT(ta->v13.emit_event(h->ctx,topic,jsonValue,0)==VISE_OK && !exact);
    EXPECT(ta->register_key(h->ctx,Input,nullptr,&key)==VISE_OK);
    EXPECT(ta->register_hud(h->ctx,Paint,nullptr,&hud)==VISE_OK);
    EXPECT(ta->register_script(h->ctx,Never,nullptr,&cancelled)==VISE_OK);
    EXPECT(ta->unregister_script(h->ctx,cancelled)==VISE_OK);
    EXPECT(ta->register_script(h->ctx,Worker,nullptr,&script)==VISE_OK);
    EXPECT(ta->register_script(h->ctx,ExitSelf,nullptr,&self)==VISE_OK);
    *info={sizeof(*info),1,4,{"first",5},{},{}};
    return VISE_OK;
}
vise_status_t VISE_CALL Second(const vise_host_api_v1* h,vise_plugin_info_v1* info) {
    b=h;
    tb=shvi_vise_guest_v14(b);
    EXPECT(tb && tb->v13.subscribe_event(h->ctx,{"*",1},Watch,nullptr,&watcher)==VISE_OK);
    EXPECT(tb->v13.subscribe_event(h->ctx,topic,Fault,nullptr,&bad)==VISE_OK);
    *info={sizeof(*info),1,4,{"second",6},{},{}};
    return VISE_OK;
}
vise_status_t VISE_CALL Failed(const vise_host_api_v1* h,vise_plugin_info_v1*) {
    auto t=shvi_vise_guest_v13(h);
    vise_handle_t handle{};
    EXPECT(t->subscribe_event(h->ctx,topic,Fault,nullptr,&handle)==VISE_OK);
    EXPECT(t->emit_event(h->ctx,{"unexpected",10},{},0)==VISE_OK);
    return VISE_ERR_NOT_SUPPORTED;
}
void Step() {
    t_inTickCallback=true;
    DrainGuestEvents();
    t_inTickCallback=false;
    g->scheduler.Tick();
    EXPECT(!ViseGuest::activeGuest && !ViseGuest::activeScript && !guestNoYield);
    NativeCheck(a,false);
}
int Test() {
    mainId=GetCurrentThreadId();
    g->capabilities={"keyboard","natives","present","script_tick"};
    EXPECT(overlay::Install(&draw::List()));
    initializingModule=GetModuleHandleW(nullptr);
    ViseGuest first(initializingModule),second(initializingModule),failed(initializingModule);
    EXPECT(first.Start(First)==SHVI_OK && second.Start(Second)==SHVI_OK);
    EXPECT(failed.Start(Failed)==SHVI_E_FAILED);
    initializingModule=nullptr;
    EXPECT(tb->unregister_script(b->ctx,script)==VISE_ERR_NOT_FOUND);
    EXPECT(ta->unregister_key(a->ctx,script)==VISE_ERR_NOT_FOUND);
    EXPECT(tb->v13.unsubscribe_event(b->ctx,once)==VISE_ERR_NOT_FOUND);
    EXPECT(ta->script_wait(a->ctx,0)==VISE_ERR_UNAVAILABLE);
    for (auto text:{"01","+1","1.","1e-","--2","{",R"("\u12ZZ")","\"a\nb\"","\xC0\x80"})
        EXPECT(ta->v13.emit_event(a->ctx,topic,{text,std::strlen(text)},0)==VISE_ERR_INVALID_ARG);
    EXPECT(ta->v13.emit_event(a->ctx,{"*",1},{},0)==VISE_ERR_INVALID_ARG);
    EXPECT(ta->v13.emit_event(a->ctx,{"t\0e",3},{},0)==VISE_ERR_INVALID_ARG);
    EXPECT(ta->v13.emit_event(a->ctx,topic,{nullptr,1},0)==VISE_ERR_INVALID_ARG);
    EXPECT(ta->v13.emit_event(a->ctx,topic,{},4)==VISE_ERR_INVALID_ARG);
    shvi_vise_draw_v1 canvas{sizeof(canvas)};
    ViseGuest::DrawHud(&first,&canvas);
    EXPECT(!frames);
    for (int i=0;i<OnlineGuard::kArmTicks;++i) g->guard.Report(GameMode::Offline);
    g_pluginsRun=true;
    g->keys.Run(VK_CONTROL,1);
    g->keys.Run(VK_F8,1);
    g->keys.Run(VK_F8,1);
    ++g->keyEpoch;
    g->keys.Run(VK_F8,1);
    g->keys.Run(VK_F8,1);
    EXPECT(keys==3);
    ViseGuest::DrawHud(&first,&canvas);
    ViseGuest::DrawHud(&first,&canvas);
    EXPECT(frames==1);
    Step();
    EXPECT(wildcard==2 && exact==1 && faults==1 && steps==1);
    EXPECT(tb->v13.unsubscribe_event(b->ctx,bad)==VISE_ERR_NOT_FOUND);
    std::thread send([]{
        char name[]="defer";
        EXPECT(ta->v13.emit_event(a->ctx,{name,5},{},0)==VISE_OK);
        name[0]='X';
    });
    send.join();
    EXPECT(!enqueued);
    Step();
    EXPECT(enqueued==1 && steps==2);
    EXPECT(ta->v13.emit_event(a->ctx,{"recurse",7},{},0)==VISE_OK);
    Step();
    EXPECT(enqueued==2 && steps==3 && nested==8);
    EXPECT(ta->unregister_script(a->ctx,script)==VISE_OK);
    EXPECT(ta->unregister_script(a->ctx,script)==VISE_ERR_NOT_FOUND);
    EXPECT(ta->v13.emit_event(a->ctx,{"burst",5},{},0)==VISE_OK);
    for (int i=0;i<255;++i) EXPECT(ta->v13.emit_event(a->ctx,{"tail",4},{},0)==VISE_OK);
    EXPECT(ta->v13.emit_event(a->ctx,topic,{},0)==VISE_ERR_UNAVAILABLE);
    Step();
    EXPECT(shutdownEvents==255 && g->scheduler.Live()==0);
    EXPECT(ta->v13.emit_event(a->ctx,{"tail",4},{},0)==VISE_OK);
    first.Stop();
    Step();
    EXPECT(!g->keys.Size() && shutdownEvents==255);
    second.Stop();
    EXPECT(!g->scheduler.Live());
    g_pluginsRun=false;
    std::printf("PASS: %d VISE 1.4 guest checks including cross-guest events, cancellation, HUD and keys\n",checks);
    return 0;
}
} // namespace contract
