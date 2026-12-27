// SPDX-License-Identifier: GPL-3.0-or-later
// Standalone C++20. In-memory catalogue fixtures, no runtime files or game.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <shvi/vice_world.h>
#include "../../src/core/plugin_motion_fx.h"
#include "../../src/core/json.h"
#include "../../src/script/hash.h"
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <mutex>
#include <type_traits>
#include <unordered_map>
#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #c); std::exit(1); } } while (0)

namespace shvi {
static std::mutex serviceMutex;
static bool host = true, isVehicle = true, wrongModel{}, swapIdentity{}, absent{};
static int mockedIdentities[2]{}, nativeCalls{};
static void* currentIdentity = &mockedIdentities[0];
static DWORD fakeEnvironment(const wchar_t* key, wchar_t* out, DWORD cap) {
    CHECK(std::wstring_view(key) == L"LOCALAPPDATA" && cap >= 8);
    wcscpy_s(out, cap, L"C:\\test");
    return 7;
}
namespace vice_config {
enum class Result { ok, denied };
struct Image { std::string text; };
static unsigned reads{};
struct Parents {
    bool pin(const std::wstring& path) {
        CHECK(path.starts_with(L"C:\\test\\ViceHook\\cache\\catalog\\1794606036\\"));
        return true;
    }
};
static Result snapshot(const std::wstring& path, Image& out) {
    ++reads;
    if (absent) return Result::denied;
    if (path.ends_with(L"\\part.json")) {
        out.text = R"([{"key":"abcdef10","kind":"part","models":["Banshee"],"values":{"3D37E0DF":0.625,"width":-0.112}},{"key":"12345678","models":[]},{"key":"76543210"}])";
    } else {
        CHECK(path.ends_with(L"\\paint.json"));
        out.text = R"([{"key":"c2526bae","kind":"paint","models":[]}])";
    }
    return Result::ok;
}
}
namespace motion_sample {
static void* identityOf(shvi_entity_ref ref) {
    return ref.lo == 11 && ref.hi == 21 ? currentIdentity : nullptr;
}
}
namespace vice_world {
static bool published() { return host; }
static bool bound(const char*) { return true; }
static bool ready() { return host; }
struct Turn { bool live() const { return host; } };
}
namespace toolkit {
static bool call(std::string_view key, std::initializer_list<std::uint64_t> args, std::uint64_t& value) {
    CHECK(args.size() == 2 && args.begin()[0] == 11 && args.begin()[1] == 21);
    ++nativeCalls;
    if (key == "DOES_ENTITY_EXIST") value = 1;
    else if (key == "IS_ENTITY_A_VEHICLE") value = isVehicle;
    else if (key == "GET_ENTITY_MODEL") {
        value = script::Mm3(wrongModel ? "other" : "banshee");
        if (swapIdentity) currentIdentity = &mockedIdentities[1];
    } else CHECK(false);
    return true;
}
}
#define GetEnvironmentVariableW fakeEnvironment
#define SHVIX extern "C"
#include "../../src/core/vice_vehicle.inc"
#undef SHVIX
#undef GetEnvironmentVariableW

using V = shvi_entity_ref;
using K = std::uint32_t;
static_assert(std::is_same_v<decltype(&getVehicleParts), int(*)(V,K*,int)>);
static_assert(std::is_same_v<decltype(&addVehiclePart), int(*)(V,K)>);
static_assert(std::is_same_v<decltype(&removeVehiclePart), int(*)(V,K)>);
static_assert(std::is_same_v<decltype(&vehicleModFits), int(*)(V,K)>);
static_assert(std::is_same_v<decltype(&vehiclePartValue), int(*)(K,K,float*)>);
static_assert(std::is_same_v<decltype(&paintNearest), int(*)(int,K,K*,K*,float*)>);
static_assert(std::is_same_v<decltype(&vehiclePaintNearest), int(*)(V,int,K,K*,K*,float*)>);

static void paint() {
    using namespace vice_vehicle;
    CHECK(ViceVehicleFeature("paintNearest") == 1 && ViceVehicleFeature("other") == -1);
    K code{}, rgb{};
    float distance{};
    CHECK(paintNearest(1, 0xB31B37, &code, &rgb, &distance));
    CHECK(code == 0xC2526BAEu && rgb == 0xB31B37 && distance == 0);
    CHECK(paintNearest(1, 0x00FF00, &code, &rgb, &distance));
    CHECK(((rgb >> 8) & 255) > (rgb >> 16) + 40 && ((rgb >> 8) & 255) > (rgb & 255) + 40);
    CHECK(distance > 0 && std::isfinite(distance));
    unsigned verified{};
    for (int slot = 1; slot <= 5; ++slot) {
        for (unsigned i = offsets[slot-1]; i < offsets[slot]; ++i) {
            CHECK(paintNearest(slot, 0xFF000000u | colours[i].rgb, &code, &rgb, &distance));
            CHECK(code == colours[i].part && rgb == colours[i].rgb && distance == 0);
            ++verified;
        }
    }
    CHECK(verified == 830 && !paintNearest(6, 1, nullptr, nullptr, nullptr));
    const auto unchanged = code;
    CHECK(!paintNearest(0, 1, &code, nullptr, nullptr) && code == unchanged);
    CHECK(!vehiclePaintNearest({11,21}, 1, 0xB31B37, &code, &rgb, &distance));
    CHECK(code == 0xC2526BAEu && rgb == 0xB31B37 && distance == 0);
    CHECK(!ViceVehicleFeature("vehiclePaintNearest") && !ViceVehicleFeature("addVehiclePart"));
    CHECK(!addVehiclePart({11,21}, code) && !removeVehiclePart({11,21}, code));
    CHECK(getVehicleParts({11,21}, &code, 1) == -1 && code == 0xC2526BAEu && !nativeCalls);
}
static void catalogues() {
    using namespace vice_vehicle;
    Catalogue rejected;
    CHECK(!parse(R"([{"key":"aaaa0001","models":[0]}])", "part", rejected));
    CHECK(!parse(R"([{"key":"aaaa0001","models":[],"models":[]}])", "part", rejected));
    CHECK(!parse(R"([{"key":"aaaa0001","models":[]},{"key":"aaaa0001"}])", "part", rejected));
    CHECK(!parse(R"([{"key":"aaaa0001","values":{"w":1e900}}])", "part", rejected));
    CHECK(!parse(R"([{"key":"aaaa0001","kind":"weapon"}])", "part", rejected));
    CHECK(rejected.rows.empty());
    CHECK(!vice_config::reads);
    absent = true;
    CHECK(readCache().rows.empty() && vice_config::reads == 2);
    absent = false;
    prepare();
    CHECK(ViceVehicleFeature("vehicleModFits") == 1 && ViceVehicleFeature("vehiclePartValue") == 1);
    float v{};
    CHECK(vehiclePartValue(0xabcdef10, 0x3D37E0DF, &v) && v == .625f);
    CHECK(vehiclePartValue(0xabcdef10, script::Joaat("WIDTH"), &v) && v == -.112f);
    CHECK(!vehiclePartValue(0xabcdef10, 2, &v) && v == -.112f);
    const V car{11,21};
    CHECK(vehicleModFits(car, 0xabcdef10) == 1);
    wrongModel = true;
    CHECK(vehicleModFits(car, 0xabcdef10) == 0);
    CHECK(vehicleModFits(car, 0x12345678) == 1 && vehicleModFits(car, 0xc2526bae) == 1);
    CHECK(vehicleModFits(car, 0x76543210) == -1 && vehicleModFits(car, 0xffffffff) == -1);
    CHECK(vehicleModFits({11,99}, 0xabcdef10) == -1);
    isVehicle = false;
    CHECK(vehicleModFits(car, 0x12345678) == -1);
    isVehicle = true;
    swapIdentity = true;
    CHECK(vehicleModFits(car, 0x12345678) == -1);
    CHECK(vice_config::reads == 4);
    host = false;
    CHECK(!ViceVehicleFeature("paintNearest") && !paintNearest(1, 0, nullptr, nullptr, nullptr));
    CHECK(!ViceVehicleFeature("vehicleModFits") && !vehiclePartValue(0xabcdef10, 0x3D37E0DF, &v));
}
}
int main() {
    shvi::paint();
    shvi::catalogues();
    std::puts("vehicle: 7 ABI signatures, 830 palette entries, fixture metadata, identity and unavailable operation cases passed");
}
