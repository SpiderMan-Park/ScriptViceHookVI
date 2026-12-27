// SPDX-License-Identifier: GPL-3.0-or-later
// Optional single-owner mode. The external runtime owns registration, script
// context, graphics and input. SHVI retains its independent offline guard,
// profile, identity and entity checks and the 1.18 service table for its ASIs.
namespace client {
struct Binding {
    const vise_host_api_v1* host{};
    HMODULE runtime{},self{};
    Key relay{};
    uint32_t (*version)(){};
    void* (*image)(size_t*){};
    BOOL (*exists)(uint64_t){};
    int (*world)(int,shvi_entity_ref*,int){};
    int (*feature)(const char*){};
    std::wstring folder;
    bool started{},reloading{},blocked{};
};
static Binding binding;
static std::mutex ownerLock;
static bool approved(GameProfile& profile){
    return OnlineGuard::Check(profile.AntiCheatModules(),profile.OnlineCommandLineFlags(),
        GetCommandLineW(),[](std::wstring_view n){return GetModuleHandleW(n.data())!=nullptr;}).ok;
}
static bool startReaders(){
    auto& s=binding;
    size_t length{};
    const auto module=static_cast<HMODULE>(s.image(&length));
    if(!module||s.version()!=profiles::scarlett.build||length!=profiles::scarlett.bytes)return false;
    auto title=pe::Module::FromLoaded(module);
    if(!title||title->image.size!=length)return false;
    auto c=std::make_unique<Core>();
    c->host.exe=module;
    c->host.exeName=L"game_scarlett_master.exe";
    c->host.shviDir=s.folder;
    c->pluginDir=s.folder+L"\\plugins";
    if(!ValidDir(s.folder)||!ValidDir(c->pluginDir)||SafeMode(s.folder))return false;
    const auto& catalog=db::Embedded();
    if(!catalog.Valid()||catalog.table.peTimestamp!=profiles::scarlett.build)return false;
    for(auto& p:CreateGta6Profiles()){
        if(!p->Matches(c->host)||!approved(*p)||!p->OpenReaders(*title))continue;
        c->profile=std::move(p);
        break;
    }
    if(!c->profile||c->profile->Build()!=s.version())return false;
    c->gameName="gta6";
    c->profileId=profiles::scarlett.id;
    c->antiCheat=c->profile->AntiCheatModules();
    c->viceHost=s.host;
    c->viceWorld=s.world;
    c->freezeReload=true;
    // QueryMode's legacy signature takes an invoker. In child mode it is
    // intentionally empty. All allowed natives use the public VISE call.
    c->invoker=std::make_unique<Invoker>([](uint64_t){return NativeTarget{};},nullptr);
    c->nativeIds=NativeIdIndex(catalog.table);
    size_t bad=0;
    c->denylist.LoadFile(s.folder+L"\\denylist.txt",&bad);
    // Crossmaps are an independent host feature; never ignore a local remap.
    const auto cm=s.folder+L"\\crossmap\\"+std::to_wstring(s.version())+L".txt";
    if(GetFileAttributesW(cm.c_str())!=INVALID_FILE_ATTRIBUTES)return false;
    c->scheduler.SetBoundary(ResetDispatch);
    c->waitHash=EngineHash("WAIT");
    g=c.release();
    log::Init(s.folder+L"\\shvi-vice.log");
    SHVI_LOG("R12: ViceHook is the only host. Waiting for %u offline ticks.",
             static_cast<unsigned>(OnlineGuard::kArmTicks));
    return true;
}
// ViceHook 0.35 runs the unload handler and shutdown on stand-in scripts
// (core.cpp:2099-2101), with no subsequent child tick for a release readback.
// Its marker list only tracks its own mapMarkerAdd* calls (spawn.cpp:2102).
// The local link, marker and loop services must not acquire such leases here.
// Compare canonical IDs so the raw _0x names and builtin.cpp aliases agree.
static constexpr bool needsReleaseTick(uint64_t id) noexcept {
    switch(id){
    case 0x54F86920946442C7ull: // ATTACH_ENTITY_TO_ENTITY
    case 0x09692FFDAAB262ACull: // BLIP_ADD_FOR_COORDS
    case 0x98DF1D7AC33CD18Cull: // _START_PTFX_LOOPED_AT_COORD
    case 0x5841BD5608DDAE5Full: // _START_PTFX_LOOPED_ON_ENTITY
    case 0x4F8D9BFB6F7973B3ull: // _START_PTFX_LOOPED_ON_ENTITY_BONE
        return true;
    default: return false;
    }
}
static bool startChildren(){
    if(!g||!g->viceHost||g->vicePlugins||!g->guard.Allowed()||g->guard.Latched())return false;
    auto& s=binding;
    if(!s.started||s.blocked||s.reloading)return false;
    if(!s.exists(db::Embedded().Id(EngineHash("GET_FRAME_COUNT"))))return false;
    for(const auto& n:db::Embedded().table.natives){
        const auto h=EngineHash(n.name);
        if(!n.deny && backed(n.name) && !g->denylist.Contains(h) && n.id &&
           !needsReleaseTick(n.id) && s.exists(n.id))
            g->bound.insert(h);
    }
    g->boundCount=static_cast<int>(g->bound.size());
    for(const char* n:{"UI_DRAW_RECT","UI_DRAW_TEXT","STRING_HASH"})
        if(!g->denylist.Contains(EngineHash(n)))g->bound.insert(EngineHash(n));
    if(!g->boundCount || !g->bound.contains(EngineHash("GET_FRAME_COUNT")))return false;
    if(!vice_backend_draw::bind([&](const char* name){return GetProcAddress(s.runtime,name);}))return false;
    g->overlayAvailable=s.feature("drawRect")==1;
    if(!vice_backend_input::attach(s.runtime,s.self,s.relay)){
        vice_backend_draw::reset();
        return false;
    }
    g->vicePlugins=true;
    SHVI_LOG("R12 child: local entity links, map markers and looping PTFX disabled (no post-reload release tick).");
    LoadPlugins();
    RecordCount();
    image_route::WarmRegisteredImages();
    SHVI_LOG("R12: %d backed native IDs, %u SHVI plugins loaded, %u rejected. ABI %d.%d",
        g->boundCount,g->accepted.load(),g->rejected.load(),SHVI_ABI_MAJOR,SHVI_ABI_MINOR);
    return true;
}
static vise_status_t attach(const vise_host_api_v1* h,HMODULE runtime,HMODULE self,Key relay) try {
    std::lock_guard lock(ownerLock);
    if(!accepts(h)||!runtime||!self||!relay)return VISE_ERR_INVALID_ARG;
    if(moduleAt(reinterpret_cast<const void*>(h->invoke_native))!=runtime||
       moduleAt(reinterpret_cast<const void*>(relay))!=self||runtime==self)return VISE_ERR_INVALID_ARG;
    if(callbackActive||g||binding.host||autoStartScheduled)return VISE_ERR_ALREADY_REGISTERED;
    Binding temp;
    temp.host=h;temp.runtime=runtime;temp.self=self;temp.relay=relay;
    temp.version=symbol<decltype(temp.version)>(runtime,"getGameVersion");
    const auto runtimeVersion=symbol<uint32_t(*)()>(runtime,"getHookVersion");
    const auto revision=runtimeVersion?runtimeVersion():0u;
    if(revision<SHVI_VICE_CONTRACT_VERSION)return VISE_ERR_ABI_MISMATCH;
    temp.exists=symbol<decltype(temp.exists)>(runtime,"nativeExists");
    temp.image=symbol<decltype(temp.image)>(runtime,"getGameImage");
    temp.world=symbol<decltype(temp.world)>(runtime,"worldGetAll");
    temp.feature=symbol<decltype(temp.feature)>(runtime,"getHookFeature");
    if(!temp.version||!temp.exists||!temp.image||!temp.world||!temp.feature)return VISE_ERR_NOT_SUPPORTED;
    CallbackProfile check;
    if(!approved(check))return VISE_ERR_UNAVAILABLE;
    wchar_t file[32768]{};
    const auto n=GetModuleFileNameW(moduleAt(reinterpret_cast<const void*>(&attach)),file,
                                     static_cast<DWORD>(std::size(file)));
    if(!n||n>=std::size(file))return VISE_ERR_UNAVAILABLE;
    temp.folder.assign(file,n);
    const auto pos=temp.folder.find_last_of(L"\\/");
    if(pos==std::wstring::npos)return VISE_ERR_UNAVAILABLE;
    temp.folder.resize(pos);
    if(!ValidDir(temp.folder)||SafeMode(temp.folder)||!ValidDir(temp.folder+L"\\plugins")||
       GetFileAttributesW((temp.folder+L"\\plugins\\ViceHook.dll").c_str())!=INVALID_FILE_ATTRIBUTES)
        return VISE_ERR_UNAVAILABLE;
    if(g_startClaimed.exchange(true))return VISE_ERR_ALREADY_REGISTERED;
    binding=std::move(temp);
    vice_directory::admit(runtime,revision,binding.feature);
    external.store(true,std::memory_order_release);
    return VISE_OK;
} catch(...){return VISE_ERR_INTERNAL;}
static void refuse(const char* why){
    binding.blocked=true;
    g_pluginsRun=false;
    if(g){g->guard.Latch(why);OverlayOffForLatch();}
    SHVI_LOG("R12 child disabled: %s",why);
    if(binding.host && binding.host->log)
        binding.host->log(binding.host->ctx,VISE_LOG_ERROR,{why,std::strlen(why)});
}
static void turn(const vise_host_api_v1* h){
    std::unique_lock lock(ownerLock,std::try_to_lock);
    if(!lock.owns_lock()||binding.host!=h||binding.blocked||binding.reloading)return;
    try{
        if(!binding.started){
            if(!binding.version())return;
            if(!startReaders()){refuse("R12: offline identity and title readers unavailable");return;}
            binding.started=true;
        }
        if(!g||g->viceHost!=h||g->guard.Latched())return;
        OnTick();
    }catch(...){refuse("R12: callback could not be completed");}
}
static void beforeReload(const vise_host_api_v1* h){
    std::unique_lock lock(ownerLock,std::try_to_lock);
    if(!lock.owns_lock()||!h||binding.host!=h||binding.reloading)return;
    binding.reloading=true;
    g_pluginsRun=false;
    if(g&&g->viceHost==h){vice_backend_input::reset();input::State().Clear();}
}
// Initialization failure and reload both use this path. No native calls here.
// Never run an offline-only cleanup with an unverified script owner.
static bool detach(const vise_host_api_v1* h) try {
    std::unique_lock lock(ownerLock,std::try_to_lock);
    if(!lock.owns_lock()||!h||binding.host!=h)return false;
    binding.reloading=true;
    g_pluginsRun=false;
    if(g){
        if(g->viceHost!=h)return false;
        vice_backend_input::detach();
        g->sounds.StopAll();
        for(auto it=g->plugins.rbegin();it!=g->plugins.rend();++it)
            if(it->module && !UnloadPlugin(*it))return false;
        WithdrawServices();
        vice_config::shutdown();
        vice_events::reset(true);
        vice_layers::reset(true);
        vice_styles::reset(true);
        vice_cards::reset();
        vice_control::reset();vice_hud::reset();vice_state::reset();vice_map::reset();
        input::State().Clear();
        resources::Stop();mount::Stop();
        vice_backend_draw::reset();
        draw::FinishTick(false);
        delete std::exchange(g,nullptr);
    }
    log::Init(L"");
    vice_directory::retire();
    binding={};
    external.store(false,std::memory_order_release);
    return true;
} catch(...){return false;}
static const Link link{sizeof(Link),protocol,attach,turn,beforeReload,detach,vice_backend_input::onKey};
} // namespace client
extern "C" __declspec(dllexport) const client::Link* shvi_vice_client(uint32_t version){
    return version==client::protocol?&client::link:nullptr;
}
