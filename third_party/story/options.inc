// SPDX-License-Identifier: GPL-3.0-or-later
// Chiev VI 0.7.6 game profile, Z-ROX cash definition, Kerosene weather.cpp.
// Optional data controls for the matched offline story build only.
namespace options42 {
using story_scene::weapons::SiteSig;
using story_scene::weapons::Global;
using story_scene::weapons::At;
using story_scene::weapons::Plausible;
using story_scene::weapons::Rd;
using gta6::kwallet::Readable;
using gta6::kwallet::Writable;
constexpr SiteSig kItemDefRegistryRead{0x03339ED9, {0x48, 0x8B, 0x05, 0xC0, 0xD6, 0x87, 0x07}, 7};  // ITEMDEF_REGISTRY_READ
constexpr SiteSig kItemDefFind{0x00B1ED80, {0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x89, 0xD6, 0x48, 0x89, 0xCF, 0xE8, 0x80, 0xFB, 0xE1, 0xFF}, 16};
constexpr std::size_t kRecLimits = 0x40, kRecLimitCount = 0x48, kLimitEntrySize = 0x10;
constexpr std::int64_t kWalletLimit = 20000, kNoLimit = 99999999;  // Z-ROX lab_money WALLET_LIMIT, NO_LIMIT
constexpr uint32_t kSnowReaderRva = 0x01F6D020;   // sub rsp,28h; vmovss xmm0,[rip+08BD93DCh] (-> 0xAB46408)
constexpr uint32_t kSnowOverrideRva = 0x0AB46408;
const uint8_t kSnowReader[] = {0x48, 0x83, 0xEC, 0x28, 0xC5, 0xFA, 0x10, 0x05, 0xDC, 0x93, 0xBD, 0x08};

uintptr_t registryPtr{};
uintptr_t (*itemDefFind)(uintptr_t,uint32_t)=nullptr;
float* snowLevel{};
bool installWallet(const pe::Region& image){
    registryPtr=0;itemDefFind=nullptr;
    return Global(image,kItemDefRegistryRead,0,&registryPtr)&&At(image,kItemDefFind,itemDefFind);
}
int changeCashLimit(uintptr_t rec,int set){
    if(!Plausible(rec)||!Readable(rec,kRecLimitCount+2)||
       Rd<uint32_t>(rec+gta6::kwallet::kDefHashOff)!=gta6::kwallet::kMoneyItem)return -1;
    const auto list=Rd<uintptr_t>(rec+kRecLimits);
    const auto n=Rd<uint16_t>(rec+kRecLimitCount);
    if(!Plausible(list)||!n||n>1024||!Readable(list,n*kLimitEntrySize))return -1;
    // Change just the currency definition's unique, recognized wallet limit.
    int64_t* field=nullptr;
    for(uint16_t i=0;i<n;++i){
        auto limit=reinterpret_cast<int64_t*>(list+i*kLimitEntrySize);
        if(*limit!=kWalletLimit&&*limit!=kNoLimit)continue;
        if(field)return -1;
        field=limit;
    }
    if(!field)return -1;
    if(set>=0){
        if(!Writable(reinterpret_cast<uintptr_t>(field),sizeof(*field)))return -1;
        *field=set?kNoLimit:kWalletLimit;
    }
    return *field==kNoLimit?1:*field==kWalletLimit?0:-1;
}
int wallet(int set){
    if(!t_tickThread||!registryPtr||!itemDefFind||set< -1||set>1)return -1;
    __try {
        const auto registry=Rd<uintptr_t>(registryPtr);
        return Plausible(registry)?changeCashLimit(itemDefFind(registry,gta6::kwallet::kMoneyItem),set):-1;
    } __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
bool installSnow(const pe::Region& image){
    snowLevel=nullptr;
    auto at=image.begin+kSnowOverrideRva;
    if(!story_scene::Site(image,kSnowReaderRva,kSnowReader,sizeof(kSnowReader))||
       !image.Contains(at,sizeof(float))||!Writable(at,sizeof(float)))return false;
    snowLevel=reinterpret_cast<float*>(at);
    return true;
}
int snow(int set){
    if(!t_tickThread||!snowLevel||set< -2||set>1000)return -2;
    __try{
        float level=*snowLevel;
        if(!(level>=-.011f&&level<=1.f))return -2;
        if(set!= -2)*snowLevel=set<0?-.01f:float(set)/1000.f;
        level=*snowLevel;
        return level<0?-1:int(level*1000.f+.5f);
    }__except(EXCEPTION_EXECUTE_HANDLER){return -2;}
}
int opening(int set){
    const auto at=story_scene::scenes::g_fn.opening;
    if(!t_tickThread||!at||set< -1||set>1||!Writable(at,1))return -1;
    return story_scene::scenes::Opening(set);
}
}
