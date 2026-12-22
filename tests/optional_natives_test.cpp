// SPDX-License-Identifier: GPL-3.0-or-later
// Standalone SDK/EngineTable contract test. No runtime, profile or game DLL.
#include "core/optional_natives.h"
#include <shvi/shvi.hpp>
#include <shvi/story.h>

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <string>

namespace {
using I32 = std::int32_t;
using I64 = std::int64_t;
using U64 = std::uint64_t;
using shvi::optional::Lookup;

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "optional_natives_test:%d: %s\n", __LINE__, #expr); \
    std::exit(EXIT_FAILURE); \
} } while (false)

struct Spec { const char* name; unsigned count; };
#define SDK_SPEC(name, count) Spec{#name, count},
constexpr Spec published[]{SHVI_STORY_CALLS(SDK_SPEC)};
#undef SDK_SPEC

static_assert(SHVI_STORY_WALLET == 0 && SHVI_STORY_BANK == 1 &&
              SHVI_STORY_STASH == 2 && SHVI_STORY_TOTAL_READ_ONLY == 3);
static_assert(SHVI_STORY_SKIP_STAGE == 0 && SHVI_STORY_RESTART_STAGE == 1 &&
              SHVI_STORY_RESTART_MISSION == 2 && SHVI_STORY_QUIT_MISSION == 3);

void CheckRegistry() {
    static_assert(std::size(published) == std::size(shvi::optional::calls));
    for (std::size_t i = 0; i < std::size(published); ++i) {
        const auto& item = published[i];
        const U64 key = shvi_engine_hash(item.name);
        CHECK(key == shvi::sdk::EngineHash(item.name));
        CHECK(key == shvi::EngineHash(item.name));
        CHECK((key >> 32) == (SHVI_ENGINE_HASH_TAG >> 32));
        std::string lower(item.name);
        for (char& c : lower) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
        CHECK(key == shvi::sdk::EngineHash(lower));
        CHECK(key == shvi::EngineHash(lower));
        const auto* found = Lookup(key);
        CHECK(found && found->key == key && found->arity == item.count);
        CHECK(item.count <= static_cast<unsigned>(shvi::Invoker::kMaxArgs));
        for (std::size_t j = 0; j < i; ++j) CHECK(key != shvi_engine_hash(published[j].name));
    }
    for (const auto& entry : shvi::optional::calls) CHECK(Lookup(entry.key) == &entry);
    CHECK(!Lookup(0));
    CHECK(!Lookup(shvi::sdk::EngineHash("OPTIONAL_TEST_UNKNOWN_NAME")));
    CHECK(!Lookup(shvi::sdk::EngineHash("GET_PLAYER_INDEX")));
}

// Use the SDK's real invoke/to_slot/from_slots and the engine's real typed
// thunk. Only the transport between them is synthetic. As in dispatch.inc,
// reject wrong arity before a thunk could default a missing argument to zero.
shvi::EngineTable table;
struct Call {
    U64 key{};
    unsigned count{};
    std::array<U64, shvi::Invoker::kMaxArgs> args{};
    std::array<U64, 4> result{};
} call;
unsigned dispatched{};

int Exists(U64 key) { return Lookup(key) && table.Find(key).Valid() ? 1 : 0; }
void Init(U64 key) { call = {}; call.key = key; }
void Push(U64 value) {
    if (call.count < call.args.size()) call.args[call.count] = value;
    ++call.count;
}
U64* Invoke() {
    call.result[0] = UINT64_MAX;
    const auto* entry = Lookup(call.key);
    const auto target = table.Find(call.key);
    if (entry && entry->arity == call.count && call.count <= call.args.size() && target.thunk && target.fn) {
        shvi::rage::NativeCallContext ctx{};
        ctx.ret = call.result.data();
        ctx.args = call.args.data();
        ctx.argCount = call.count;
        ++dispatched;
        target.thunk(target.fn, &ctx);
    }
    return call.result.data();
}

// Pin the existing signatures independently of the registry, without placing
// an upper bound on the number of future optional calls.
template<class R, class... Args>
void Bind(const char* name, U64 key, R (*fn)(Args...)) {
    CHECK(shvi::sdk::EngineHash(name) == key);
    CHECK(Lookup(key) && Lookup(key)->arity == sizeof...(Args));
    CHECK(!shvi::native_exists(name));
    table.Bind(key, fn);
    CHECK(shvi::native_exists(name));
    const auto before = dispatched;
    for (unsigned n = 0; n <= static_cast<unsigned>(shvi::Invoker::kMaxArgs) + 1; ++n) {
        if (n == sizeof...(Args)) continue;
        Init(key);
        for (unsigned j = 0; j < n; ++j) Push(j);
        CHECK(Invoke()[0] == UINT64_MAX);
        CHECK(dispatched == before);
    }
}

// Wide values exercise transport only. These are not in-game balance limits.
constexpr I64 wide = 0x12345678ABCDEF01LL;
constexpr U64 lo = 0xFEDCBA9876543210ULL, hi = 0x0123456789ABCDEFULL;
constexpr U64 plate = 0x3837363534334241ULL;  // AB345678
I64 Read(I32 which) { return which == SHVI_STORY_TOTAL_READ_ONLY ? wide : -7; }
I32 Assign(I32 bucket, I64 value) {
    return bucket == SHVI_STORY_STASH && value == wide ? 0 : -3;
}
I32 Mission(I32 action) { return action == SHVI_STORY_QUIT_MISSION ? 1 : -7; }
I32 Playing() { return 3; }
I32 Skip() { return -1; }
U64 PlateRead(U64 a, U64 b) { return a == lo && b == hi ? plate : UINT64_MAX; }
I32 PlateSet(U64 a, U64 b, U64 text) { return a == lo && b == hi && text == plate ? 1 : 0; }

void CheckTransport() {
    using shvi::sdk::EngineHash;
    CHECK(!shvi::native_exists("VI_MONEY_BALANCE"));
    CHECK(shvi::invoke<I64>(EngineHash("VI_MONEY_BALANCE"), 0) == -1);
    CHECK(shvi::invoke<I64>(EngineHash("OPTIONAL_TEST_UNKNOWN_NAME")) == -1);
    CHECK(dispatched == 0);

    Bind("VI_MONEY_BALANCE",       0x56490000EBCD88DBULL, &Read);
    Bind("VI_MONEY_BUCKET_SET",    0x564900009E6CB989ULL, &Assign);
    Bind("VI_MISSION_UI_ACTION",   0x564900009C131421ULL, &Mission);
    Bind("VI_CUTSCENES_PLAYING",   0x564900001272861BULL, &Playing);
    Bind("VI_SKIP_CUTSCENES",      0x56490000868FD98CULL, &Skip);
    Bind("VI_VEHICLE_PLATE_READ",  0x56490000B4452401ULL, &PlateRead);
    Bind("VI_VEHICLE_PLATE_SET",   0x56490000A10D69ADULL, &PlateSet);

    CHECK(shvi::native_exists("vi_money_balance"));
    CHECK(!shvi::native_exists("OPTIONAL_TEST_UNKNOWN_NAME"));
    CHECK(shvi::invoke<I64>(EngineHash("VI_MONEY_BALANCE"), SHVI_STORY_TOTAL_READ_ONLY) == wide);
    CHECK(shvi::invoke<I64>(EngineHash("VI_MONEY_BALANCE"), -1) == -7);
    CHECK(shvi::invoke<I32>(EngineHash("VI_MONEY_BUCKET_SET"), SHVI_STORY_STASH, wide) == 0);
    CHECK(shvi::invoke<I32>(EngineHash("VI_MONEY_BUCKET_SET"), SHVI_STORY_STASH, -wide) == -3);
    CHECK(call.args[1] == static_cast<U64>(-wide));
    CHECK(call.result[0] == static_cast<U64>(I64{-3}));
    CHECK(shvi::invoke<I32>(EngineHash("VI_MISSION_UI_ACTION"), SHVI_STORY_QUIT_MISSION) == 1);
    CHECK(shvi::invoke<I32>(EngineHash("VI_MISSION_UI_ACTION"), -1) == -7);
    CHECK(shvi::invoke<I32>(EngineHash("VI_CUTSCENES_PLAYING")) == 3);
    CHECK(shvi::invoke<I32>(EngineHash("VI_SKIP_CUTSCENES")) == -1);
    CHECK(shvi::invoke<U64>(EngineHash("VI_VEHICLE_PLATE_READ"), lo, hi) == plate);
    CHECK(shvi::invoke<U64>(EngineHash("VI_VEHICLE_PLATE_READ"), hi, lo) == UINT64_MAX);
    CHECK(shvi::invoke<I32>(EngineHash("VI_VEHICLE_PLATE_SET"), lo, hi, plate) == 1);
    CHECK(shvi::invoke<I32>(EngineHash("VI_VEHICLE_PLATE_SET"), hi, lo, plate) == 0);
    CHECK(dispatched == 12);
}
}  // namespace

int main() {
    CheckRegistry();
    shvi_api api{};
    api.size = static_cast<std::uint32_t>(sizeof(api));
    api.abi_major = SHVI_ABI_MAJOR;
    api.abi_minor = SHVI_ABI_MINOR;
    api.native_init = &Init;
    api.native_push64 = &Push;
    api.native_call = &Invoke;
    api.native_exists = &Exists;
    shvi::api() = &api;
    CheckTransport();
    shvi::api() = nullptr;
    std::printf("Optional natives: %zu registered, %zu typed stubs, %u calls\n",
                std::size(published), table.Size(), dispatched);
    return EXIT_SUCCESS;
}
