// SPDX-License-Identifier: GPL-3.0-or-later
// Standalone ABI failure contracts. No game, host, hooks, or script required.
#include <windows.h>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cstdio>

#define SHVIX extern "C"
#include "../../src/core/vice_story.inc"
#undef SHVIX

int main(){
    vice_story::Flow state{TRUE,TRUE,TRUE,22};
    if(getFlowState(&state) || state.running || state.ticking || state.busy || state.activeNodes ||
       getFlowState(nullptr))return 1;
    uint32_t ids[]={0x1234abcd,123};
    if(getFlowActiveNodes(ids,2)!=-1 || ids[0]!=0x1234abcd || ids[1]!=123 ||
       getFlowActiveNodes(nullptr,0)!=-1)return 2;
    char buf[64]{};
    if(flowRun("",buf,64)!=0 || !std::strstr(buf,"unavailable"))return 3;
    char small[]="XXXXX";
    if(flowRun("active",small,4) || std::memcmp(small,"err\0X",5))return 4;
    if(flowRun("start",small,1) || small[0] || small[1]!='r')return 5;
    if(flowRun("stop",small+1,0) || flowRun(nullptr,small+1,-1) || small[1]!='r' ||
       flowRun(nullptr,nullptr,1))return 6;
    if(holdGameSaves(0)!=UINT32_MAX || holdGameSaves(500)!=UINT32_MAX ||
       holdGameSaves(MAXDWORD)!=UINT32_MAX || autosaveRunning()!=-1)return 7;
    if(phoneAppAdd(1,123) || phoneAppShown(1)!=-1 || phoneAppRemove(1) ||
       phoneAppShown(0)!=-1)return 8;
    std::puts("Story, save and phone unavailable contracts passed.");
    return 0;
}
