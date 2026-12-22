// SPDX-License-Identifier: GPL-3.0-or-later
// Optional vehicle identification for offline story builds.
#include "../../../third_party/story/plate.inc"
namespace plate_api {
using Word=std::uint64_t;
using namespace plate_data;
struct Context {
    EntityResolveFn resolve{};
    std::uintptr_t pool{}, image{};
} state;
std::uintptr_t Current(shvi_entity_ref id) {
    if (!t_tickThread || !id.lo || !state.pool || !state.resolve) return false;
    alignas(16) const Word pair[2]={id.lo,id.hi};
    auto obj=reinterpret_cast<std::uintptr_t>(SehResolve(state.resolve,pair));
    if (!obj) return false;
    std::uintptr_t items[1024]{};
    bool ready=false;
    const auto count=SehLiveItems(state.pool, items, std::size(items), &ready);
    if (!ready || !count) return false;
    for (size_t i=0; i<count && i<std::size(items); ++i) if(items[i]==obj) return obj;
    return false;
}
Word Read(Word lo, Word hi) {
    shvi_entity_ref id{lo,hi};
    char text[9]{};
    const auto live=Current(id);
    if (!live || !seh_read_vehicle_plate_text(state.image,id,live,text)) return UINT64_MAX;
    try {
        auto str=sanitize_plate_text(text);
        if (str.empty() || str.size()>8) return UINT64_MAX;
        Word word=0;
        std::memcpy(&word,str.data(),str.size());
        return word;
    } catch (...) { return UINT64_MAX; }
}
std::int32_t Set(Word lo, Word hi, Word value) {
    if (!value || value==UINT64_MAX || Read(lo,hi)==UINT64_MAX) return -1;
    char text[9]{}, decoded[9]{};
    std::memcpy(text,&value,8);
    try {
        auto normalized=sanitize_plate_text(text);
        if (normalized.empty() || normalized.size()>8) return -1;
        Word expected=0;
        std::memcpy(&expected,normalized.data(),normalized.size());
        if (expected!=value) return -1;
        const auto live=Current({lo,hi});
        if (!live || !seh_set_vehicle_plate_text(state.image,{lo,hi},live,normalized.c_str(),decoded)) return -1;
        return Read(lo,hi)==expected ? 1 : 0;
    } catch (...) { return -1; }
}
void Bind(const pe::Module& exe, EngineTable& table, EntityResolveFn resolve, std::uintptr_t pool) {
    state={};
    if (!resolve || !pool || !exe.image.begin) return;
    const auto regions=exe.ExecutableRegions();
    for (const auto offset:{kRvaVehicleResolve,kRvaVehicleVisualC16,kRvaGetPlateData,
                             kRvaSetPlateText,kRvaGetPlateText,kRvaApplyPlateShader}) {
        if (offset>=exe.image.size || std::none_of(regions.begin(),regions.end(),
            [&](const auto& r){return r.Contains(exe.image.begin+offset);}))return;
    }
    if (exe.image.size != gta6::kwallet::kImageSize) return;
    state={resolve,pool,exe.image.begin};
    table.Bind(EngineHash("VI_VEHICLE_PLATE_READ"),&Read);
    table.Bind(EngineHash("VI_VEHICLE_PLATE_SET"),&Set);
    SHVI_LOG("vehicle text: read and set available");
}
}
