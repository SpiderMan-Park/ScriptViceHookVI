// Included after registration.inc. Manifest capabilities are fixed before
// ASI load. The optional hot-reload capability is published separately.
// A service can be polled from another thread. Publish only after initialization
// and withdraw before deleting Core. Never hold this lock across plugin code.
static std::mutex serviceMutex;
static bool servicesVisible=false;
static void WithdrawServices() {
    std::lock_guard lock(serviceMutex);
    servicesVisible=false;
}
static bool HasCapability(std::string_view name) {
    return g && std::find(g->capabilities.begin(), g->capabilities.end(), name) != g->capabilities.end();
}

static const char* SessionHost() noexcept {
    return g->viceHost ? "vicehook" : g->portable ? "portable" : g->adapter ? "vise" : runner::Name(g->family);
}

static void PrepareServices() {
    const auto build = ApiGameBuild();
    auto& caps = g->capabilities;
    caps=plugins::Capabilities(SessionHost(),!g->portable && g->family!=runner::Family::None,
        g->adapter!=nullptr,g->viceHost!=nullptr,g->boundCount>0,g->overlayAvailable);
    if (resources::Start(g->host.shviDir, build) == SHVI_OK) caps.emplace_back("resources");
    else SHVI_LOG("packs: service unavailable. Check the packs directory.");
    // Explicit portable hosts may inspect a local drop without starting any game adapter.
    const bool inspect=g->portable && mount::HasAssets(g->host.shviDir);
    const auto status=g->viceHost ? SHVI_MOUNT_E_NOT_FOUND : g->earlyStage ? *g->earlyStage :
        inspect ? mount::StartAssets(g->host.shviDir,build) : mount::Start(g->host.shviDir,build);
    if (status==SHVI_OK) caps.emplace_back("mount");
    if (status!=SHVI_MOUNT_E_NOT_FOUND) {
        shvi_mount_summary_v1 stage{};
        mount::Api()->summary(&stage);
        SHVI_LOG("mount: %d, %u files, %u streams, %s",status,stage.file_count,stage.stream_count,stage.detail);
    }
    const auto* packs=resources::Api();
    shvi_resources_summary_v1 report{};
    if (!packs->summary(&report)) {
        SHVI_LOG("packs: %u active, %u disabled, %u rejected, %u keys, %u conflicts",
            report.active_count,report.disabled_count,report.rejected_count,report.resource_count,report.conflict_count);
        for(uint32_t i=0;i<report.pack_count && report.rejected_count;i++){
            shvi_pack_info_v1 pack{};
            if(!packs->pack(i,&pack) && pack.state!=SHVI_PACK_ACTIVE && pack.state!=SHVI_PACK_DISABLED)
                SHVI_LOG("pack %s skipped: %s",pack.folder,pack.detail);
        }
    }
    std::lock_guard lock(serviceMutex);
    servicesVisible=true;
}

static int ReadSession(shvi_session_v1* out) {
    if (!out) return SHVI_E_INVALID_ARG;
    *out = {};
    out->size = sizeof *out;
    strcpy_s(out->runtime, build::version);
    std::lock_guard serviceLock(serviceMutex);
    if (!servicesVisible) return SHVI_OK;
    out->build = ApiGameBuild();
    out->ticks = g->frameNo.load();
    out->accepted = g->accepted.load();
    out->rejected = g->rejected.load();
    out->natives = g->guard.Latched() ? 0 : g->boundCount;
    strcpy_s(out->host, SessionHost());
    strcpy_s(out->profile, g->adapter ? "callback" : g->profileId.c_str());
    out->state = g->guard.Latched() ? SHVI_SESSION_BLOCKED :
        g_pluginsRun.load() ? SHVI_SESSION_ACTIVE : out->ticks ? SHVI_SESSION_PAUSED : SHVI_SESSION_LOADING;
    return SHVI_OK;
}

static int ProbeCapability(const char* name) {
    std::lock_guard lock(serviceMutex);
    if(!servicesVisible||!g||!name||strnlen_s(name,128)>=128)return 0;
    if(std::string_view(name)=="script_cleanup")
        return g->hot.cleanupAvailable.load()&&!g->guard.Latched();
    return HasCapability(name);
}
static int ReadPlugin(std::uint32_t i, shvi_plugin_v1* out) {
    if (!out) return SHVI_E_INVALID_ARG;
    *out = {};
    out->size = sizeof *out;
    std::lock_guard serviceLock(serviceMutex);
    if (!servicesVisible) return SHVI_E_NOT_READY;
    std::lock_guard lock(g->publicationMu);
    if (i >= g->published.size()) return SHVI_E_INVALID_ARG;
    const auto& p = g->published[i];
    out->result = p.rc;
    if (!WideCharToMultiByte(CP_UTF8, 0, p.name.c_str(), -1, out->file, sizeof out->file, nullptr, nullptr))
        strcpy_s(out->file, "(long filename)");
    strncpy_s(out->id, p.id.c_str(), _TRUNCATE);
    strncpy_s(out->version, p.version.c_str(), _TRUNCATE);
    strncpy_s(out->reason, p.reason.c_str(), _TRUNCATE);
    return SHVI_OK;
}

static int ClaimName(void* module, const char* key, bool acquire) {
    std::lock_guard serviceLock(serviceMutex);
    if (!servicesVisible || (acquire && g->guard.Latched())) return SHVI_E_NOT_READY;
    auto owner = ModuleOf(module);
    if (!owner || (!KnownPlugin(owner) && (acquire || g->retiring.load() != owner))) return SHVI_E_INVALID_ARG;
    if (!key || !*key || strnlen_s(key, 96) >= 96) return SHVI_E_INVALID_ARG;
    if (acquire && g->viceHost && std::string_view(key)=="time.scale")return SHVI_E_UNSUPPORTED;
    for (const char* p=key; *p; ++p)
        if (!(*p>='a' && *p<='z') && !(*p>='0' && *p<='9') && *p!='-' && *p!='_' && *p!='.')
            return SHVI_E_INVALID_ARG;
    try {
        std::lock_guard lock(g->claimMu);
        if (acquire) {
            if (g->retiring.load()==owner || g->claims.size() >= 4096) return SHVI_E_FAILED;
            const auto result=g->claims.emplace(key,owner);
            return result.first->second==owner ? SHVI_OK : SHVI_E_FAILED;
        }
        auto it=g->claims.find(key);
        if (it==g->claims.end() || it->second!=owner) return SHVI_E_INVALID_ARG;
        g->claims.erase(it);
        return SHVI_OK;
    } catch (...) { return SHVI_E_FAILED; }
}
static const shvi_runtime_v1 runtimeServices{
    sizeof(shvi_runtime_v1), 1, 0, ReadSession, ProbeCapability, ReadPlugin,
    [](void* m,const char* k){return ClaimName(m,k,true);},
    [](void* m,const char* k){return ClaimName(m,k,false);}
};
static void Reject(const std::wstring& name, const std::string& id, const std::string& version,
                   const std::string& reason) {
    PluginRecord r;
    r.planRejected=true;
    r.name=name; r.id=id; r.version=version; r.reason=reason; r.rc=SHVI_E_UNSUPPORTED;
    SHVI_LOG("skipped %s: %s", Narrow(name).c_str(), reason.c_str());
    g->plugins.push_back(std::move(r));
}
