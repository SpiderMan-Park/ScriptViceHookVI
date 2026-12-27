// SPDX-License-Identifier: GPL-3.0-or-later
// ABI compatibility only. There is no SHVI provider of these capabilities.
// Exclude these names from positive feature reports. In particular, a mission
// indicator does not identify the story runner, and a generic save operation
// cannot establish that the free-roam autosave queue is empty.
namespace vice_story {
struct Flow {
    BOOL running, ticking, busy;
    int activeNodes;
};
static_assert(sizeof(Flow)==16 && offsetof(Flow,activeNodes)==12);
}

// Read requests report unknown, never a successful "empty" result. No node
// IDs are returned and the caller's ID array is left alone on failure.
SHVIX BOOL getFlowState(vice_story::Flow* out){
    if(out)*out={};
    return FALSE;
}
SHVIX int getFlowActiveNodes(uint32_t*,int){return -1;}
SHVIX int autosaveRunning(){return -1;}
SHVIX int phoneAppShown(uint32_t){return -1;}

// Reject commands without dispatch, including status requests. No save is
// queued, suppressed, released or discarded. No phone tiles are registered.
SHVIX int flowRun(const char*,char* out,int cap){
    constexpr char message[]="error: story flow unavailable in this host";
    if(out && cap>0){
        const auto n=(std::min)(sizeof(message)-1,static_cast<size_t>(cap-1));
        std::memcpy(out,message,n);
        out[n]='\0';
    }
    return 0;
}
SHVIX uint32_t holdGameSaves(DWORD){return UINT32_MAX;}
SHVIX BOOL phoneAppAdd(uint32_t,uint64_t){return FALSE;}
SHVIX BOOL phoneAppRemove(uint32_t){return FALSE;}
