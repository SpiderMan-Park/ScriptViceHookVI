#include "../../src/core/vice_input.h"
#include "../../src/core/input_block.h"
#include <cassert>
#include <cstdio>
int main(){
    using namespace shvi::vice_input;
    Registry x;
    int a=0,b=1;
    auto l=x.push(&a,"one",1);
    auto r=x.push(&b,"two",2);
    assert(l>0&&r>l&&x.muted(&a)&&!x.muted(&b));
    assert(!x.pop(0)&&!x.pop(-1));
    int q[]{0x11,0x52},rev[]{0x52,0x11},bad[]{0x52,0x52};
    auto id=x.claim(&a,"first","test",q,2);
    assert(id>0&&x.claim(&b,"second","binding",rev,2)>id);
    assert(!x.claim(&b,"bad","key",bad,2)&&!x.claim(&b,"bad","key",q,4));
    std::string detail;
    assert(x.conflicts(id,detail)==1&&detail.find("second")!=std::string::npos);
    assert(!x.hold(&a,0x10)&&!x.hold(&b,0x80000000u));
    assert(x.hold(&a,0x10010)&&x.hold(&b,0x20));
    x.remove(&b);detail.clear();
    assert(!x.muted(&a)&&x.conflicts(id,detail)==0&&x.consume()==0x10000&&x.consume()==0);
    assert(x.pop(l)&&!x.pop(l));
    ReleaseLatch release;
    assert(release.filter(0x10020,0x10020)==0x10020);
    assert(release.filter(0x10020,0)==0x10020);
    assert(release.filter(0,0)==0&&release.filter(0x10020,0)==0);
    assert(release.filter(0,0x80000)==0x80000&&release.filter(0,0)==0);
    shvi::input::BlockState gate;
    gate.RequestPad(0x30001);gate.Publish(40);
    assert(gate.MaskedPad(39)==0&&gate.MaskedPad(40)==0x30001);
    assert(gate.MaskedPad(539)==0x30001&&gate.MaskedPad(540)==0);
    gate.Publish(541);assert(!gate.MaskedPad(541));
    gate.RequestPad(1);gate.Publish(542);gate.Clear();assert(!gate.MaskedPad(542));
    bool live=true;
    assert(release.filter(0x20,0x20)==0x20);
    auto mask=gate.MaskedPad(543,&live);
    assert(!live && !mask && !release.filter(0x20,mask,live));
    gate.RequestPad(0x20);gate.Publish(544);
    mask=gate.MaskedPad(544,&live);
    assert(live&&release.filter(0x20,mask,live)==0x20);
    gate.Publish(545);mask=gate.MaskedPad(545,&live);
    assert(live&&release.filter(0x20,mask,live)==0x20);
    mask=gate.MaskedPad(1045,&live);
    assert(!live&&!release.filter(0x20,mask,live));
    assert(!release.filter(0x20,0));
    std::puts("owners / key chords / gamepad mask and release / expiry passed");
}
