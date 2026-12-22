// SPDX-License-Identifier: GPL-3.0-or-later
// Optional, build-specific operations behind ordinary native discovery.
// The profile is the only place allowed to bind these operations. A plugin
// may query each name independently using the unchanged 1.18 interface.
#include "../../../third_party/story/scenes.inc"
#include "../../../third_party/story/inventory.inc"
#include "../../../third_party/story/options.inc"
namespace story_api {
using I32 = std::int32_t;
using I64 = std::int64_t;
I64 Read(I32 bucket) {
    if (!t_tickThread) return gta6::kwallet::kNotGameThread;
    if (bucket < 0 || bucket > 3) return -gta6::kwallet::Invalid;
    return gta6::kwallet::Balance(bucket);
}
I32 Assign(I32 bucket, I64 amount) {
    if (!t_tickThread) return gta6::kwallet::kNotGameThread;
    auto walletCap=gta6::kwallet::kWalletCap;
    if(bucket==0 && amount>walletCap && options42::wallet(-1)==1)walletCap=options42::kNoLimit;
    if (bucket < 0 || bucket > 2 || amount < 1 ||
        amount > (bucket ? gta6::kwallet::kBuckMeCap : walletCap))
        return gta6::kwallet::Invalid;
    return gta6::kwallet::SetBucket(bucket, amount, walletCap);
}
I32 Mission(I32 action) {
    if (!t_tickThread) return gta6::menyoo::kNotGameThread;
    if (action < 0 || action > 3) return gta6::menyoo::kBadArgument;
    return gta6::menyoo::MissionUiAction(action);
}
I32 Playing() { return t_tickThread ? story_scene::scenes::Playing() : -1; }
I32 Skip() { return t_tickThread ? story_scene::scenes::SkipAll() : -1; }
void Bind(const pe::Region& image, EngineTable& table) {
    const bool cash = gta6::kwallet::Install(image.begin,image.size);
    const bool tasks = gta6::menyoo::InstallMission(image.begin,image.size);
    const bool scenes = story_scene::scenes::InstallScenes(image);
    const bool slots=cash&&inventory42::install();
    const bool limits=cash&&options42::installWallet(image);
    const bool snow=options42::installSnow(image);
    if(slots){
        table.Bind(EngineHash("VI_INVENTORY_SLOT_FITS"),&inventory42::fits);
        table.Bind(EngineHash("VI_INVENTORY_ADD_AT"),&inventory42::add);
    }
    if(limits)table.Bind(EngineHash("VI_WALLET_LIMIT"),&options42::wallet);
    if(snow)table.Bind(EngineHash("VI_SNOW_LEVEL"),&options42::snow);
    SHVI_LOG("story options: inventory=%d extra=%d limit=%d snow=%d",int(slots),int(inventory42::fallback),int(limits),int(snow));
    if (cash) {
        table.Bind(EngineHash("VI_MONEY_BALANCE"), &Read);
        table.Bind(EngineHash("VI_MONEY_BUCKET_SET"), &Assign);
    }
    if (tasks) table.Bind(EngineHash("VI_MISSION_UI_ACTION"), &Mission);
    if (scenes) {
        table.Bind(EngineHash("VI_FAST_OPENING"),&options42::opening);
        table.Bind(EngineHash("VI_CUTSCENES_PLAYING"), &Playing);
        table.Bind(EngineHash("VI_SKIP_CUTSCENES"), &Skip);
    }
    SHVI_LOG("story APIs: accounts=%d mission=%d scenes=%d",int(cash),int(tasks),int(scenes));
}
} // namespace story_api
