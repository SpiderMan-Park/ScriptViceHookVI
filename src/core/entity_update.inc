// SPDX-License-Identifier: GPL-3.0-or-later
// Synchronous observation, using the same eligibility checks as motion
// control and the profile's existing immediate-position preflight. No
// script/native dispatch, pending work, receipt mutation or cached result.
namespace entity_update {
static_assert(offsetof(shvi_entity_update_v1,query)==8 && sizeof(shvi_entity_update_v1)==16);
static uint32_t observeFocus() {
    // A disappearing window is not a request to install input handling.
    std::lock_guard guard(serviceMutex);
    return foregroundEpochLocked(nullptr,false);
}
__declspec(noinline) static int query(shvi_entity_ref ref) {
    if (!ref.lo) return SHVI_E_INVALID_ARG;
    // ready() begins with a thread-local script-turn check. Do not inspect
    // the non-atomic world or module lists until this turn is eligible.
    const auto denied=[](const char* cause,int rc=SHVI_E_NOT_READY){
        if(timing::active())SHVI_LOG("[perf step-service] t=%llu thread=%lu cause=%s rc=%d",
            static_cast<unsigned long long>(timing::stamp()),GetCurrentThreadId(),cause,rc);
        return rc;
    };
    if (!motion_control::ready()) return denied("context");
    if (!canvasOwner(_ReturnAddress())) return SHVI_E_BLOCKED;

    static const uint64_t requested=EngineHash("SET_ENTITY_COORDS_NO_OFFSET");
    if (ApiNativeExists(requested)!=1) return SHVI_E_UNSUPPORTED;
    const uint64_t mapped=g->crossmap.size()?g->crossmap.Map(requested):requested;
    if (mapped!=requested) return SHVI_E_UNSUPPORTED;
    const auto focus=observeFocus();
    if (!focus) return denied("focus");
    const auto epoch=motion_sample::clockState.epoch;
    const auto tick=g->frameNo.load();
    // NativePreflight consumes only the two reference words. Do not build
    // a command or populate staging. A subsequent write must still perform
    // all its own validation, including the update-time preflight.
    alignas(16) const uint64_t refWords[]{ref.lo,ref.hi};
    const int rc=g->profile->NativePreflight(requested,mapped,refWords,2);
    if (rc!=SHVI_OK) return denied("preflight",rc);
    if (!motion_control::ready() || motion_sample::clockState.epoch!=epoch ||
        g->frameNo.load()!=tick || observeFocus()!=focus) return denied("changed");
    return SHVI_OK;
}
static const shvi_entity_update_v1 api{sizeof(shvi_entity_update_v1),
    SHVI_ENTITY_UPDATE_ABI_MAJOR,SHVI_ENTITY_UPDATE_ABI_MINOR,query};
} // namespace entity_update
