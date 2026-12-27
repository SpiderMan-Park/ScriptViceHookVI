#include "core/vice_transport.h"
#include <cassert>
#include <cstdio>
static unsigned calls;
static vise_status_t VISE_CALL native(void*,uint64_t id,vise_native_ctx_v1* c){
    assert(c->size==sizeof(*c)&&!c->flags&&!c->return_count);
    ++calls;
    if(id==1){assert(c->arg_count==2&&c->args[1]==42);c->returns[0]=8;c->returns[1]=77;c->return_count=2;return VISE_OK;}
    if(id==2)return VISE_ERR_UNAVAILABLE;
    if(id==3){c->return_count=6;return VISE_OK;}
    if(id==4)return VISE_ERR_INTERNAL;
    return VISE_ERR_NOT_SUPPORTED;
}
int main(){
    static_assert(!shvi::client::backed("SET_ENTITY_COORDS_NO_OFFSET"));
    static_assert(!shvi::client::backed("SET_ENTITY_COORDS"));
    static_assert(!shvi::client::backed("SET_TIME_SCALE"));
    static_assert(!shvi::client::backed("WAIT"));
    static_assert(shvi::client::backed("SET_ENTITY_VELOCITY"));
    static_assert(shvi::client::backed("GET_FRAME_COUNT"));
    shvi::client::CheckedCalls check{};
    vise_host_api_v1 h{};
    h.invoke_native=native;
    uint64_t args[]{1,42},out[4]{4,4,4,4};
    auto send=[&](uint64_t id){return check.invoke(&h,id,args,2,out);};
    assert(check.invoke(&h,3,args,33,out)==SHVI_E_INVALID_ARG&&!calls);
    assert(send(1)==SHVI_OK&&out[0]==8&&out[1]==77&&!out[2]&&!out[3]);
    assert(send(2)==SHVI_E_NOT_READY&&out[0]==0&&out[1]==0);
    assert(send(2)==SHVI_E_NOT_READY&&calls==3);
    assert(send(3)==SHVI_E_FAILED&&!check.allows(3));
    assert(send(4)==SHVI_E_FAILED&&calls==5);
    assert(send(3)==SHVI_E_UNSUPPORTED&&send(4)==SHVI_E_UNSUPPORTED&&calls==5);
    assert(send(1)==SHVI_OK&&calls==6);
    std::puts("PASS fault isolation, reply length, zeroing, no automatic write retries.");
}
