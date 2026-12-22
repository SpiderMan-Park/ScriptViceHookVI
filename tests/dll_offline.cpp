// Inert-host smoke test. Run outside a game/loader with the absolute DLL path.
// No imports from the test target; failures stay visible in Release builds.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shvi/shvi.h>
#include <shvi/services.h>
#include <shvi/toolkit.h>
#include <shvi/controls.h>
#include <shvi/canvas.h>
#include <shvi/sound.h>
#include <shvi/menu.h>
#include <shvi/game_mount.h>
#include "build_version.h"
#include <string_view>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <filesystem>

namespace {
using GetApi = const shvi_api* (*)(std::uint32_t);
using NameLookup = std::uint64_t (*)(const char*);
using DrawTextFn = void (*)(const char*, float, float, float, std::uint32_t, int);
using DrawRectFn = void (*)(float, float, float, float, std::uint32_t);
using DirectCall = std::uint64_t* (*)();
static_assert(SHVI_ABI_MAJOR == 1 && SHVI_ABI_MINOR == 18);
static_assert(sizeof(void*) == 8 && sizeof(shvi_entity_ref) == 16);
static_assert(sizeof(shvi_api) == 392 && offsetof(shvi_api, log) == 8);
static_assert(offsetof(shvi_api, ui_texture_remove) == 384);
static_assert(offsetof(shvi_api, tick_register) == 104);
static_assert(offsetof(shvi_api, native_hash_from_id) == 344);

const char* volatile lastStep = "entry";
unsigned checks = 0;
unsigned unexpectedCallbacks = 0;
void callback(void*) { ++unexpectedCallbacks; }
void keyCallback(std::uint32_t, int, void*) { ++unexpectedCallbacks; }
void presentCallback(const shvi_present_info*, void*) { ++unexpectedCallbacks; }

#define CHECK(expr) do { \
    lastStep = #expr; ++checks; \
    if (!(expr)) { std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #expr); return false; } \
} while (false)

// An idle host may reject the same operation as invalid, unready, blocked or
// unsupported. A success, a fabricated handle or an arbitrary number is a bug.
bool refused(int status) {
    return status == SHVI_E_NOT_READY || status == SHVI_E_INVALID_ARG ||
           status == SHVI_E_BLOCKED || status == SHVI_E_UNSUPPORTED;
}
bool zeroReply(const std::uint64_t* r) {
    return r && !r[0] && !r[1] && !r[2] && !r[3];
}
bool checkTable(const shvi_api* a) {
    CHECK(a != nullptr);
    CHECK(a->size == sizeof(shvi_api));
    CHECK(a->abi_major == 1 && a->abi_minor == 18);
    CHECK(shvi_api_compatible(a));
    // Order and presence are checked by field, not by treating a struct as
    // an array of void pointers. No raw game access functions are invoked.
    size_t slot = 0;
#define SLOT(f) do { \
    CHECK(offsetof(shvi_api, f) == 8 + 8 * slot); \
    CHECK(SHVI_API_HAS(a, f) && a->f != nullptr); ++slot; \
} while (false)
    SLOT(log); SLOT(game_name); SLOT(game_build); SLOT(is_blocked);
    SLOT(script_register); SLOT(module_unregister); SLOT(script_wait);
    SLOT(native_init); SLOT(native_push64); SLOT(native_call);
    SLOT(global_ptr); SLOT(keyboard_register); SLOT(tick_register);
    SLOT(world_get_all); SLOT(entity_ptr); SLOT(static_ptr);
    SLOT(present_register); SLOT(present_unregister); SLOT(native_exists);
    SLOT(script_function_call); SLOT(script_object_pin); SLOT(script_object_unpin);
    SLOT(hud_subtitle_show); SLOT(hud_subtitle_clear); SLOT(hud_help_show); SLOT(hud_help_clear);
    SLOT(script_context_enter); SLOT(script_context_leave);
    SLOT(script_native_task); SLOT(script_task_is_completed); SLOT(script_owner_tick);
    SLOT(input_block); SLOT(notify); SLOT(texture_load); SLOT(draw_image); SLOT(ped_create);
    SLOT(game_image); SLOT(game_find); SLOT(game_call); SLOT(game_hook); SLOT(game_unhook);
    SLOT(game_tls); SLOT(native_hash_from_id); SLOT(script_point_register);
    SLOT(script_point_unregister); SLOT(ui_texture_add); SLOT(ui_texture_status);
    SLOT(ui_texture_remove);
#undef SLOT
    CHECK(slot == 48);
    return true;
}

bool checkIdle(const shvi_api* a) {
    CHECK(a->game_name() != nullptr);
    CHECK(a->game_build() == 0);
    CHECK(a->is_blocked() == 0 || a->is_blocked() == 1);
    auto* const self = SHVI_THIS_MODULE;
    CHECK(refused(a->script_register(self, nullptr, nullptr)));
    CHECK(refused(a->tick_register(self, nullptr, nullptr)));
    CHECK(refused(a->keyboard_register(nullptr, nullptr)));
    CHECK(refused(a->present_register(nullptr, nullptr)));
    CHECK(refused(a->script_register(self, callback, nullptr)));
    CHECK(refused(a->tick_register(self, callback, nullptr)));
    CHECK(refused(a->keyboard_register(keyCallback, nullptr)));
    CHECK(refused(a->present_register(presentCallback, nullptr)));
    CHECK(refused(a->present_unregister(presentCallback, nullptr)));
    lastStep = "idle module_unregister / script_wait";
    a->module_unregister(nullptr);
    a->module_unregister(self);
    a->script_wait(0);

    const auto testName = shvi_engine_hash("GET_GAME_TIMER");
    CHECK(a->native_exists(0) == 0);
    CHECK(a->native_exists(testName) == 0);
    CHECK(a->native_hash_from_id(0) == 0);
    CHECK(zeroReply(a->native_call()));
    lastStep = "idle native_init / native_push64";
    a->native_init(0);
    a->native_push64(0);
    CHECK(zeroReply(a->native_call()));

    shvi_entity_ref ref{};
    CHECK(a->global_ptr(0) == nullptr);
    CHECK(a->static_ptr(1, 0, 0) == nullptr);
    CHECK(a->entity_ptr(nullptr) == nullptr);
    CHECK(a->entity_ptr(&ref) == nullptr);
    CHECK(refused(a->world_get_all(SHVI_ENTITY_PED, &ref, 1)));
    CHECK(refused(a->world_get_all(SHVI_ENTITY_VEHICLE, nullptr, 0)));
    CHECK(refused(a->world_get_all(SHVI_ENTITY_OBJECT, nullptr, 1)));
    CHECK(refused(a->world_get_all(SHVI_ENTITY_PICKUP, &ref, -1)));
    CHECK(!ref.lo && !ref.hi);

    std::uint64_t out = 0, arg = 1;
    std::int32_t done = 0;
    CHECK(refused(a->script_owner_tick()));
    CHECK(refused(a->script_context_enter(1)));
    CHECK(refused(a->script_context_leave()));
    CHECK(refused(a->script_function_call(1, 0, &arg, 1, &out, 1)));
    CHECK(refused(a->script_function_call(0, 0, nullptr, 1, nullptr, 1)));
    CHECK(refused(a->script_object_pin(1, &out)));
    CHECK(refused(a->script_object_pin(0, nullptr)));
    CHECK(refused(a->script_object_unpin(1)));
    CHECK(refused(a->script_native_task(testName, 1, &arg, 1, &out)));
    CHECK(refused(a->script_native_task(0, 0, nullptr, 0, nullptr)));
    CHECK(refused(a->script_task_is_completed(1, &done)));
    CHECK(refused(a->script_task_is_completed(0, nullptr)));
    CHECK(out == 0 && done == 0);
    CHECK(refused(a->ped_create(1, 1.f, 1.f, 1.f, 0.f, 1, &ref)));
    CHECK(refused(a->ped_create(0, 0.f, 0.f, 0.f, 0.f, 0, nullptr)));
    CHECK(!ref.lo && !ref.hi);

    CHECK(refused(a->hud_subtitle_show("offline", 50)));
    CHECK(refused(a->hud_subtitle_show(nullptr, 0)));
    CHECK(refused(a->hud_subtitle_clear()));
    CHECK(refused(a->hud_help_show("offline", 50, &out)));
    CHECK(refused(a->hud_help_show(nullptr, 0, nullptr)));
    CHECK(refused(a->hud_help_clear(1)));
    CHECK(refused(a->notify("offline", 50)));
    CHECK(refused(a->notify(nullptr, 0)));
    CHECK(refused(a->input_block(0)));
    CHECK(refused(a->texture_load(self, nullptr, nullptr)));
    CHECK(refused(a->draw_image(1, .1f, .2f, .3f, .4f, 0xffffffffu)));
    CHECK(refused(a->ui_texture_add(self, nullptr, nullptr, 0, nullptr)));
    CHECK(refused(a->ui_texture_add(self, "offline", nullptr, 0, &out)));
    CHECK(refused(a->ui_texture_status("offline")));
    CHECK(refused(a->ui_texture_status(nullptr)));
    CHECK(refused(a->ui_texture_remove("offline")));
    CHECK(refused(a->ui_texture_remove(nullptr)));
    CHECK(refused(a->script_point_register(self, 0, nullptr, nullptr)));
    CHECK(refused(a->script_point_unregister(0, nullptr, nullptr)));
    CHECK(out == 0 && unexpectedCallbacks == 0);
    return true;
}

bool checkExports(HMODULE dll) {
    constexpr const char* names[] = {
        "scriptRegister", "scriptRegisterAdditionalThread", "scriptUnregister", "scriptWait",
        "nativeInit", "nativePush64", "nativeCall", "shviNativeByName",
        "drawText", "drawRect", "keyboardHandlerRegister", "keyboardHandlerUnregister",
        "blockGameInput", "createTexture", "drawImage", "gameInView", "getGameBase",
        "getGameVersion", "getGlobalPtr", "getNativeCount", "getPluginCount", "getPluginInfo",
        "getTextWidth", "logLine", "nativeExists", "shviEntityPtr", "shviGetStatus",
        "shviKeyDown", "shviLanguage", "shviLastError", "shviLog", "shviMark", "shviModFolder",
        "shviModsDir", "shviNativeExists", "shviRejectedPlugins", "shviStaticPtr",
        "shviStaticSlot", "shviVersion", "shvi_get_api", "showNotification", "spawnPed",
        "vise_plugin_init", "vise_plugin_shutdown", "worldGetAllObjects", "worldGetAllPeds",
        "worldGetAllVehicles", "eventSubscribe", "eventUnsubscribe", "eventEmit", "getHookFeature", "hudSubtitle", "hudSubtitleClear", "getHookVersion", "getHookBuild", "getLayerName", "getGameBuildName", "blockGameKey", "worldGetAll", "spawnVehicle", "spawnObject", "giveWeapon", "vehiclePlateGet", "vehiclePlateSet", "shvi_query_service"
    };
    for (auto name : names) {
        if (!GetProcAddress(dll, name)) {
            std::fprintf(stderr, "Missing direct export: %s\n", name);
            return false;
        }
        ++checks;
    }
    const auto version = std::bit_cast<const char* (*)()>(GetProcAddress(dll, "shviVersion"));
    CHECK(version && std::string_view(version()) == shvi::build::directVersion);
    const auto lookup = std::bit_cast<NameLookup>(GetProcAddress(dll, "shviNativeByName"));
    const auto call = std::bit_cast<DirectCall>(GetProcAddress(dll, "nativeCall"));
    const auto text = std::bit_cast<DrawTextFn>(GetProcAddress(dll, "drawText"));
    const auto rect = std::bit_cast<DrawRectFn>(GetProcAddress(dll, "drawRect"));
    CHECK(lookup(nullptr) == 0);
    CHECK(lookup("") == 0);
    CHECK(zeroReply(call()));
    lastStep = "direct drawText / drawRect outside any game callback";
    text(nullptr, 0.f, 0.f, .03f, 0xffffffffu, 0);
    text("offline", .1f, .2f, .03f, 0xffffffffu, 0);
    rect(.1f, .2f, .1f, .1f, 0xffffffffu);
    return true;
}

bool verify(HMODULE dll) {
    const auto query = std::bit_cast<shvi_query_service_fn>(GetProcAddress(dll,"shvi_query_service"));
    CHECK(query && !query(SHVI_GAME_MOUNT_SERVICE,2));
    CHECK(!query(SHVI_TOOLKIT_SERVICE,2));
    CHECK(!query(SHVI_MENU_SERVICE,2)&&!query(SHVI_CONTROLS_SERVICE,2));
    auto sound=static_cast<const shvi_sound_v1*>(query(SHVI_SOUND_SERVICE,1));
    CHECK(sound&&sound->size==sizeof(*sound)&&!query(SHVI_SOUND_SERVICE,2));
    CHECK(!sound->play(nullptr,1,0)&&!sound->stop(-1)&&!sound->volume(1,0));
    auto canvas=static_cast<const shvi_canvas_v1*>(query(SHVI_CANVAS_SERVICE,1));
    CHECK(canvas&&canvas->size==sizeof(*canvas)&&!query(SHVI_CANVAS_SERVICE,2));
    CHECK(!canvas->pixels(nullptr,0,0)&&!canvas->update(42,nullptr,0,0));
    auto menus=static_cast<const shvi_menu_v1*>(query(SHVI_MENU_SERVICE,1));
    auto controls=static_cast<const shvi_controls_v1*>(query(SHVI_CONTROLS_SERVICE,1));
    CHECK(menus&&controls&&menus->size==sizeof(*menus)&&controls->size==sizeof(*controls));
    CHECK(!menus->page_add(nullptr,"sample")&&menus->item_add(0,nullptr)==-1&&!menus->list(nullptr,0));
    CHECK(!menus->take_open()&&!menus->use(1,0,0)&&!menus->page_open(1));
    CHECK(controls->money_get(0)<0&&!controls->money_add(1,25));
    CHECK(controls->item_count({},123)<0&&!controls->give_item({},1,2));
    shvi_mouse_v1 cursor{};shvi_pad_v1 pad{};
    CHECK(!controls->mouse(&cursor)&&!controls->pad(&pad)&&!controls->pad_kind());
    char idleKey[12]{};CHECK(!controls->key_text(0,idleKey,12));
    const auto* tk=static_cast<const shvi_toolkit_v1*>(query(SHVI_TOOLKIT_SERVICE,1));
    CHECK(tk && tk->size==sizeof(*tk) && tk->abi_major==1 && tk->version()==0x20000);
    char buf[64]{};
    CHECK(tk->version_text(buf,64)>0 && std::string_view(buf)==shvi::build::version);
    CHECK(tk->version_text(buf,1)==0 && !buf[0]);
    CHECK(tk->block_key(-1)==SHVI_E_INVALID_ARG && tk->block_key(13)!=SHVI_OK);
    CHECK(tk->feature("getHookBuild")==1 && tk->feature("spawnVehicle")==0);
    CHECK(tk->feature("madeUp")==-1 && !tk->subtitle_tagged("idle",1000) && !tk->clear_tagged(1));
    CHECK(!tk->emit("idle","{}") && !tk->subscribe(nullptr,"*",nullptr,nullptr) && !tk->unsubscribe(1));
    CHECK(tk->enumerate(-1,nullptr,0)==SHVI_E_INVALID_ARG);
    shvi_entity_ref example{1,2};
    CHECK(!tk->vehicle_create(0,{},0,&example) && !example.lo && !example.hi);
    CHECK(!tk->object_create(1,{},&example) && !tk->give_weapon({},1));
    CHECK(!tk->plate_get({},buf,64) && !buf[0] && !tk->plate_set({},"a"));
    const auto* gm = static_cast<const shvi_game_mount_v1*>(query(SHVI_GAME_MOUNT_SERVICE,1));
    CHECK(gm && gm->size==sizeof(*gm) && gm->abi_major==1 && gm->abi_minor==0);
    CHECK(gm->summary && gm->summary(nullptr)==SHVI_E_INVALID_ARG);
    shvi_game_mount_summary_v1 status{};
    CHECK(gm->summary(&status)==SHVI_OK && status.size==sizeof(status));
    CHECK(status.state==SHVI_GAME_MOUNT_OFF && !status.platform_hits && !status.stream_registered);
    CHECK(!GetModuleHandleW(L"vise_core.dll") && !GetModuleHandleW(L"vise-vfs.asi"));
    const auto getApi = std::bit_cast<GetApi>(GetProcAddress(dll, "shvi_get_api"));
    CHECK(getApi != nullptr);
    CHECK(getApi(0) == nullptr);
    CHECK(getApi(2) == nullptr);
    CHECK(getApi(UINT32_MAX) == nullptr);
    lastStep = "shvi_get_api(1)";
    const auto* api = getApi(1);
    CHECK(api != nullptr && getApi(1) == api);
    if (!checkTable(api) || !checkIdle(api) || !checkExports(dll)) return false;
    CHECK(getApi(1) == api && api->game_build() == 0);
    return true;
}

bool pass(const wchar_t* absolute) {
    CHECK(GetModuleHandleW(absolute) == nullptr);
    lastStep = "LoadLibraryExW";
    HMODULE dll = LoadLibraryExW(absolute, nullptr,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dll) {
        std::fprintf(stderr, "LoadLibraryExW failed: %lu\n", GetLastError());
        return false;
    }
    const bool ok = verify(dll);
    CHECK(FreeLibrary(dll) != FALSE);
    CHECK(GetModuleHandleW(absolute) == nullptr);
    return ok;
}

bool guardedPass(const wchar_t* absolute) {
#if defined(_MSC_VER)
    __try {
        return pass(absolute);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        std::fprintf(stderr, "SEH 0x%08lX at %s\n", GetExceptionCode(), lastStep);
        return false; // stop now; never continue a test after a fault
    }
#else
    return pass(absolute);
#endif
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc != 2 || !std::filesystem::path(argv[1]).is_absolute()) {
        std::fprintf(stderr, "Usage: dll_offline <absolute-path-to-DLL>\n");
        return 2;
    }
    const auto path = std::filesystem::path(argv[1]).lexically_normal();
    if (!_wcsicmp(path.parent_path().filename().c_str(), L"mods")) {
        std::fprintf(stderr, "Use an isolated output directory away from any mods auto-start path.\n");
        return 2;
    }
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    constexpr unsigned cycles = 4;
    for (unsigned i = 0; i < cycles; ++i) {
        if (!guardedPass(path.c_str())) return 1;
    }
    std::printf("PASS: %u inert load/check/unload cycles, %u checks; SHVI ABI %u.%u, "
                "48 named slots, %zu bytes; direct exports and idle-call guards. No game session.\n",
                cycles, checks, unsigned(SHVI_ABI_MAJOR), unsigned(SHVI_ABI_MINOR), sizeof(shvi_api));
    return 0;
}
