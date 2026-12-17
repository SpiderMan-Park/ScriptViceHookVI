// An explicit VISE guest driven by the same profile and readiness gate as drive().
// Supply a mock presentation transport. This fixture creates no windows.
namespace guest_test {
const vise_host_api_v1* host{};
vise_handle_t tick{}, ui{}, faulty{};
int ticks{}, frames{}, faults{};
overlay::PresentFn present{};
void* user{};
int Bind(overlay::PresentFn fn,void* data) {
    EXPECT(!present && fn && data);
    present=fn;
    user=data;
    return SHVI_OK;
}
int Unbind(overlay::PresentFn fn,void* data) {
    EXPECT(fn==present && data==user);
    present=nullptr;
    user=nullptr;
    return SHVI_OK;
}
void VISE_CALL Tick(void*,double seconds) {
    EXPECT(seconds>=0);
    vise_native_ctx_v1 ctx{};
    ctx.size=sizeof(ctx);
    EXPECT(host->invoke_native(nullptr,timerId,&ctx)==VISE_ERR_INVALID_ARG);
    EXPECT(host->invoke_native(host->ctx,0,&ctx)==VISE_ERR_INVALID_ARG);
    EXPECT(host->invoke_native(host->ctx,timerId,&ctx)==VISE_OK && ctx.returns[0]==3421);
    ++ticks;
}
void VISE_CALL Draw(void*) {
    vise_native_ctx_v1 ctx{};
    ctx.size=sizeof(ctx);
    EXPECT(host->invoke_native(host->ctx,timerId,&ctx)==VISE_ERR_UNAVAILABLE);
    ++frames;
    if (frames==2) EXPECT(host->unregister_ui(host->ctx,ui)==VISE_OK);
}
void VISE_CALL Fault(void*) {
    ++faults;
    RaiseException(0xE0000022,0,0,nullptr);
}
vise_status_t VISE_CALL Init(const vise_host_api_v1* h,vise_plugin_info_v1* info) {
    host=h;
    EXPECT(vise_host_compatible(h) && shvi_vise_guest_v12(h));
    const auto* extra=shvi_vise_guest_v12(h);
    shvi_vise_image_v1 image{};
    EXPECT(extra->target_image(h->ctx,&image)==VISE_ERR_INVALID_ARG);
    image.size=sizeof(image);
    EXPECT(extra->target_image(h->ctx,&image)==VISE_ERR_UNAVAILABLE);
    int32_t has=-1;
    EXPECT(h->query_capability(h->ctx,{"target_image",12},&has)==VISE_OK && !has);
    EXPECT(h->query_capability(h->ctx,{"natives",7},&has)==VISE_OK && has);
    EXPECT(h->query_capability(h->ctx,{"overlay",7},&has)==VISE_OK && has);
    uint64_t id{};
    EXPECT(h->resolve_native_name(h->ctx,{"GET_GAME_TIMER",14},&id)==VISE_OK && id==timerId);
    vise_native_ctx_v1 ctx{};
    ctx.size=sizeof(ctx);
    EXPECT(h->invoke_native(h->ctx,id,&ctx)==VISE_ERR_UNAVAILABLE);
    EXPECT(h->register_tick(nullptr,Tick,nullptr,&tick)==VISE_ERR_INVALID_ARG && !tick.id);
    EXPECT(h->register_tick(h->ctx,Tick,nullptr,&tick)==VISE_OK);
    EXPECT(h->register_ui(h->ctx,{"",0},Draw,nullptr,&ui)==VISE_ERR_INVALID_ARG && !ui.id);
    EXPECT(h->register_ui(h->ctx,{"bad",3},Fault,nullptr,&faulty)==VISE_OK);
    EXPECT(h->register_ui(h->ctx,{"hud",3},Draw,nullptr,&ui)==VISE_OK);
    EXPECT(h->unregister_ui(h->ctx,tick)==VISE_ERR_NOT_FOUND);
    EXPECT(h->unregister_tick(h->ctx,ui)==VISE_ERR_NOT_FOUND);
    EXPECT(h->unregister_ui(h->ctx,{ui.id,ui.generation+1})==VISE_ERR_NOT_FOUND);
    *info={sizeof(*info),1,2,{"visible",7},{"1",1},{"qa",2}};
    return VISE_OK;
}
vise_status_t VISE_CALL Invalid(const vise_host_api_v1*,vise_plugin_info_v1* info) {
    *info={sizeof(*info),1,1,{nullptr,3},{},{}};
    return VISE_OK;
}
void Start(ViseGuest& guest) {
    g->capabilities={"present","natives","script_tick"};
    initializingModule=GetModuleHandleW(nullptr);
    ViseGuest invalid(initializingModule);
    EXPECT(invalid.Start(Invalid,Bind,Unbind)==SHVI_E_ABI_MISMATCH);
    EXPECT(guest.Start(Init,Bind,Unbind)==SHVI_OK);
    initializingModule=nullptr;
    EXPECT(present && user && ticks==0);
    vise_handle_t late{};
    EXPECT(host->register_tick(host->ctx,Tick,nullptr,&late)==VISE_ERR_INVALID_ARG);
}
void Frame(int expectedTicks,int expectedFrames,int expectedFaults) {
    present({},user);
    EXPECT(ticks==expectedTicks && frames==expectedFrames && faults==expectedFaults);
}
void Stop(ViseGuest& guest) {
    EXPECT(host->unregister_ui(host->ctx,ui)==VISE_ERR_NOT_FOUND);
    EXPECT(host->unregister_ui(host->ctx,faulty)==VISE_ERR_NOT_FOUND);
    EXPECT(host->unregister_tick(host->ctx,tick)==VISE_OK);
    guest.Stop();
    guest.Stop();
    EXPECT(!present && !user);
}
} // namespace guest_test
