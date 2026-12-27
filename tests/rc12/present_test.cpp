// SPDX-License-Identifier: GPL-3.0-or-later
// Standalone C++20/MSVC simulation of the overlay's recursive callback lock.
// No window, graphics device, game or plugin is loaded.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <map>
#include <mutex>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #c); std::exit(1); } } while (0)

namespace shvi {
constexpr int SHVI_OK = 0;
static std::mutex serviceMutex;
static bool servicesVisible = true;
static std::atomic<bool> g_pluginsRun{true}, known{true};
static int owners[2]{}, handles[5]{};
static const auto first = reinterpret_cast<HMODULE>(&owners[0]);
static const auto second = reinterpret_cast<HMODULE>(&owners[1]);
static thread_local HMODULE callbackModule = first, releasing{};
static thread_local void* loadingBatch{};
struct Core {
    bool adapter{}, portable{}, overlayAvailable{true}, viceHost{};
    struct Guard { bool value{}; bool Latched() const { return value; } } guard;
    std::atomic<HMODULE> retiring{};
};
static Core host;
static auto* g = &host;
static HMODULE ModuleOf(const void*) { return callbackModule; }
static bool KnownPlugin(HMODULE h) { return known.load() && h && h != g->retiring.load(); }
static int faults{};
namespace overlay {
struct PresentContext {
    std::uint32_t width{1920}, height{1080}, format{28}, backBufferIndex{2};
    void* swapChain{&handles[0]};
    void* device{&handles[1]};
    void* queue{&handles[2]};
    void* list{&handles[3]};
    void* backBuffer{&handles[4]};
    std::uint64_t rtv{0x123456789abcdef0ULL};
};
using Callback = void (*)(const PresentContext&, void*);
static std::recursive_mutex render;
static std::vector<std::pair<Callback, void*>> callbacks;
static std::atomic<bool> draining{};
static bool failRegister{}, disabled{}, seen{};
struct Status { bool disabled; };
static Status GetStatus() {
    CHECK(!loadingBatch);
    std::lock_guard lock(render);
    return {disabled};
}
static bool PresentSeen() { return seen && !disabled; }
static int RegisterPresent(Callback fn, void* user) {
    CHECK(!loadingBatch);
    std::lock_guard lock(render);
    if (failRegister) return -1;
    callbacks.emplace_back(fn, user);
    return SHVI_OK;
}
static int UnregisterPresent(Callback fn, void* user) {
    CHECK(!loadingBatch);
    if (host.retiring.load()) draining.store(true);
    std::lock_guard lock(render);
    return std::erase(callbacks, std::make_pair(fn,user)) ? SHVI_OK : -1;
}
static void frame(const PresentContext& c = {}) {
    std::lock_guard lock(render);
    const auto snapshot = callbacks;
    seen = true;
    for (const auto& [fn, key] : snapshot) fn(c, key);
}
}
#define SHVI_LOG(...) (++faults)
#define SHVIX extern "C"
#include "../../src/core/vice_present.inc"
#undef SHVIX
#undef SHVI_LOG
static_assert(std::is_same_v<decltype(&presentRegister), int(*)(vice_present::Fn,void*)>);
static_assert(std::is_same_v<decltype(&presentUnregister), int(*)(int)>);
static_assert(std::is_same_v<decltype(&presentSeen), int(*)()>);

using Frame = vice_present::Info;
static int visits{};
static void inspect(const Frame* c, void* user) {
    CHECK(user == &visits && c && c->size == 72 && c->swapChain == &handles[0]);
    CHECK(c->device == &handles[1] && c->queue == &handles[2] && c->commandList == &handles[3]);
    CHECK(c->backBuffer == &handles[4] && c->rtv == 0x123456789abcdef0ULL);
    CHECK(c->width == 1920 && c->height == 1080 && c->format == 28);
    ++visits;
}
static void removeOne(const Frame*, void* user) {
    CHECK(presentUnregister(*static_cast<int*>(user)));
}
static void throwsCpp(const Frame*, void*) { throw 11; }
static void throwsSeh(const Frame*, void*) { RaiseException(0xe0010001u, 0, 0, nullptr); }
static void registration() {
    CHECK(VicePresentFeature("other") == -1 && VicePresentFeature("presentSeen") == 1);
    CHECK(!presentSeen() && !presentRegister(nullptr, nullptr));
    overlay::frame();
    CHECK(presentSeen());
    known.store(false);
    CHECK(!presentRegister(&inspect, &visits));
    loadingBatch = &visits;
    const auto rejected = presentRegister(&inspect, &visits);
    CHECK(rejected > 0 && overlay::callbacks.empty());
    loadingBatch = nullptr;
    SetLastError(123);
    CHECK(!vice_present::finishAttach(nullptr) && GetLastError() == 123);
    CHECK(!presentUnregister(rejected) && overlay::callbacks.empty());
    loadingBatch = &visits;
    const auto staged = presentRegister(&inspect, &visits);
    const auto erased = presentRegister(&inspect, &visits);
    CHECK(staged > rejected && erased > staged && presentUnregister(erased));
    callbackModule = second;
    const auto other = presentRegister(&inspect, &visits);
    callbackModule = first;
    loadingBatch = nullptr;
    CHECK(vice_present::finishAttach(first) && !presentUnregister(other));
    overlay::frame();
    CHECK(visits == 0);
    known.store(true);
    overlay::frame();
    CHECK(visits == 1 && presentUnregister(staged) && !presentUnregister(staged));

    overlay::disabled = true;
    CHECK(!presentSeen() && !presentRegister(&inspect, &visits));
    overlay::disabled = false;
    overlay::failRegister = true;
    CHECK(!presentRegister(&inspect, &visits));
    overlay::failRegister = false;
    CHECK(vice_present::entries.empty());
}
static void dispatchCases() {
    int peer{};
    const int killer = presentRegister(&removeOne, &peer);
    peer = presentRegister(&inspect, &visits);
    CHECK(killer && peer > killer);
    const auto stale = overlay::callbacks.back();
    overlay::frame();
    CHECK(visits == 1 && !presentUnregister(peer) && presentUnregister(killer));
    const int self = presentRegister(&removeOne, &peer);
    peer = self;
    overlay::frame();
    CHECK(!presentUnregister(self) && overlay::callbacks.empty());
    const int cpp = presentRegister(&throwsCpp, nullptr);
    const int seh = presentRegister(&throwsSeh, nullptr);
    const int survivor = presentRegister(&inspect, &visits);
    callbackModule = second;
    const int survivor2 = presentRegister(&inspect, &visits);
    callbackModule = first;
    overlay::frame();
    CHECK(faults == 2 && visits == 3 && survivor2 > survivor);
    CHECK(!presentUnregister(cpp) && !presentUnregister(seh) && overlay::callbacks.size() == 2);
    stale.first({}, stale.second);
    CHECK(visits == 3);
    overlay::PresentContext invalid{};
    invalid.rtv = 0;
    overlay::frame(invalid);
    g_pluginsRun.store(false);
    overlay::frame();
    g_pluginsRun.store(true);
    g->guard.value = true;
    CHECK(!presentSeen() && !presentRegister(&inspect, &visits));
    overlay::frame();
    g->guard.value = false;
    CHECK(visits == 3);
    vice_present::removeOwner(first);
    CHECK(!presentUnregister(survivor));
    overlay::frame();
    CHECK(visits == 4 && presentUnregister(survivor2) && overlay::callbacks.empty());
}

struct Handshake {
    std::promise<void> entered, resume;
    int id{};
};
static void selfRetire(const Frame*, void* user) {
    auto& state = *static_cast<Handshake*>(user);
    CHECK(presentUnregister(state.id));
    state.entered.set_value();
    state.resume.get_future().wait();
}
static void unloadDuringCallback() {
    using namespace std::chrono_literals;
    Handshake state;
    state.id = presentRegister(&selfRetire, &state);
    auto render = std::async(std::launch::async, [] { overlay::frame(); });
    CHECK(state.entered.get_future().wait_for(2s) == std::future_status::ready);
    auto unload = std::async(std::launch::async, [] {
        host.retiring.store(first);
        vice_present::removeOwner(first);
    });
    const auto until = std::chrono::steady_clock::now() + 2s;
    while (!overlay::draining.load() && std::chrono::steady_clock::now() < until) std::this_thread::yield();
    CHECK(overlay::draining.load() && unload.wait_for(0s) == std::future_status::timeout);
    state.resume.set_value();
    CHECK(render.wait_for(2s) == std::future_status::ready && unload.wait_for(2s) == std::future_status::ready);
    render.get();
    unload.get();
    CHECK(overlay::callbacks.empty() && vice_present::entries.empty());
    CHECK(!presentRegister(&inspect, &visits));
    host.retiring.store(nullptr);
}
}
int main() {
    shvi::registration();
    shvi::dispatchCases();
    shvi::unloadDuringCallback();
    std::puts("present: ABI layout, staged loads, snapshot cancellation, C++/SEH fault cleanup and unload drain passed");
}
