// Use the public 1.1 prefix plus checked extension tables. No SHVI imports.
#include <shvi/vise_guest.h>

namespace {
const vise_host_api_v1* host;
const shvi_vise_host_v14* tasks;
vise_handle_t subscription{},script{};
constexpr vise_str_view_t topic{"example.pulse",13};

void VISE_CALL Receive(void*,vise_str_view_t,vise_str_view_t) {
    constexpr char message[]="VisePulse received its deferred event.";
    host->log(host->ctx,VISE_LOG_INFO,{message,sizeof(message)-1});
}

void VISE_CALL Run(void*) {
    if (tasks->script_wait(host->ctx,0)!=VISE_OK) return;
    tasks->v13.emit_event(host->ctx,topic,{"true",4},SHVI_VISE_DEFERRED);
}
} // namespace

VISE_PLUGIN_ENTRY(const vise_host_api_v1* h,vise_plugin_info_v1* info) {
    tasks=shvi_vise_guest_v14(h);
    if (!tasks || !info) return VISE_ERR_ABI_MISMATCH;
    int32_t supported{};
    if (h->query_capability(h->ctx,{"events",6},&supported)!=VISE_OK || !supported ||
        h->query_capability(h->ctx,{"fibers",6},&supported)!=VISE_OK || !supported)
        return VISE_ERR_NOT_SUPPORTED;
    host=h;
    *info={sizeof(*info),1,4,{"VisePulse",9},{"1.0.0",5},{}};
    auto result=tasks->v13.subscribe_event(h->ctx,topic,Receive,nullptr,&subscription);
    if (result!=VISE_OK) return result;
    result=tasks->register_script(h->ctx,Run,nullptr,&script);
    if (result!=VISE_OK) tasks->v13.unsubscribe_event(h->ctx,subscription);
    return result;
}
VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* h) {
    tasks->v13.unsubscribe_event(h->ctx,subscription);
    // The script may already have returned.
    tasks->unregister_script(h->ctx,script);
}
