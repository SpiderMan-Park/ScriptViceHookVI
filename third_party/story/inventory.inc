// SPDX-License-Identifier: GPL-3.0-or-later
// Kerosene 0.14.1-alpha wallet.cpp (MIT), including Maxello1's request path.
// Adapted for the offline SHVI profile. No user pointers or caller-selected inventories.
namespace inventory42 {
using namespace gta6::kwallet;
constexpr uint64_t kNoTransactionRva = 0x0AB3CD80;  // uint32: the transaction id the game uses for "none"
constexpr uint64_t kQueryOff = 0x198;               // inventory -> its transaction query
constexpr uint32_t kPayReason = 0xBC9403C8u;        // the reason the game files a cash credit under
constexpr uint64_t kNewTransactionRva = 0x02EC2410;  // tx* (query*, uint32 reason, uint8 flags)
constexpr uint64_t kFindSlotsRva = 0x008F8C70;       // uint8 (query*, uint32 item, int64 amount, SlotList*, definition*, null): each slot and what fits in it
constexpr uint64_t kMakeChangeRva = 0x02EBA520;      // void (out change, uint32 item, int64 amount, slot*, uint32 slot id, uint8, uint32 reason, const uint8 id[16], uint64, uint8)
constexpr uint64_t kAddChangeRva = 0x015A4F20;       // void (tx*, change*, uint8 flags)
constexpr uint64_t kFreeChangeRva = 0x00BFE920;      // void (change*)
constexpr uint64_t kCommitRva = 0x00DAABA0;          // void (query*, uint32* transaction, tx**): the game owns the tx from here
constexpr uint64_t kFreeRva = 0x04D9C130;            // void (void*)
constexpr uint64_t kNoItemIdRva = 0x0ABB6900;        // 16 bytes: the instance id the game uses for "a new one"
constexpr uint64_t kTxChangesOff = 0x16C;            // tx -> uint32 how many changes it holds
const Sig kBankPaySigs[] = {
    {uint32_t(kNewTransactionRva), {0x48, 0x83, 0xEC, 0x28, 0x89, 0xD0, 0x48, 0x8D, 0x54, 0x24, 0x27, 0x44}},
    {uint32_t(kFindSlotsRva), {0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81}},
    {uint32_t(kMakeChangeRva), {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81, 0xEC, 0x48}},
    {uint32_t(kAddChangeRva), {0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x81, 0xEC, 0x18, 0x02, 0x00, 0x00}},
    {uint32_t(kFreeChangeRva), {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48}},
    {uint32_t(kCommitRva), {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x89, 0xD6, 0x49, 0x8B}},
    {uint32_t(kFreeRva), {0xE9, 0x1B, 0x00, 0x00, 0x00, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC}},
};
constexpr uint32_t kSlotSize = 0x38;
// The list the slot search fills: it starts on its own four slots and moves to the game's heap when there are more.
struct alignas(16) SlotList {
    uint32_t capacity, count;
    uint8_t* data;
    uint8_t own[4 * kSlotSize];
};
static_assert(offsetof(SlotList, data) == 0x08 && offsetof(SlotList, own) == 0x10, "slot list layout");
bool validList(const SlotList& slots) {
    if (slots.count > slots.capacity) return false;
    if (!slots.data) return !slots.count;
    if (slots.data == slots.own) return slots.count <= sizeof(slots.own) / kSlotSize;
    return Readable(reinterpret_cast<uintptr_t>(slots.data), slots.count ? std::min(slots.count,256u) * kSlotSize : 1);
}
using NewTransactionFn = uint64_t(__fastcall*)(uint64_t query, uint32_t reason, uint8_t flags, uint32_t zero);  // #125: r9 is passed (0)
using FindSlotsFn = uint8_t(__fastcall*)(uint64_t query, uint32_t item, int64_t amount, SlotList* out, void* definition, void* snapshot);
using MakeChangeFn = void(__fastcall*)(void* change, uint32_t item, int64_t amount, const uint8_t* slot, uint32_t slotId, uint8_t, uint32_t reason,
                                       const uint8_t* id, uint64_t, uint8_t);
using AddChangeFn = void(__fastcall*)(uint64_t tx, void* change, uint8_t flags);
using FreeChangeFn = void(__fastcall*)(void* change);
using CommitFn = void(__fastcall*)(uint64_t query, uint32_t* transaction, uint64_t* tx);
using FreeFn = void(__fastcall*)(void* p);
using DeleteTransactionFn = void(__fastcall*)(uint64_t tx, uint32_t freeIt);

// A character's own inventory, as the game files it.
struct Purse {
    uint64_t inventory = 0, storage = 0, query = 0;
    uint32_t id = 0;
    bool same(const Purse& o) const { return inventory == o.inventory && query == o.query && id == o.id && storage == o.storage; }
};

struct SlotOwner { uint64_t guid[2]; uint32_t slot; int64_t fits; };
bool active=false, fallback=false, faulted=false;
bool purse(Purse* p) {
    if(!active || faulted || g_faulted || !t_tickThread || !GuardedPed(&p->inventory))return false;
    return Peek(p->inventory+0x0C,&p->id,4)&&p->id&&p->id!=UINT32_MAX&&
           Peek(p->inventory+0x10,&p->storage,8)&&Readable(p->storage,8)&&
           Peek(p->inventory+kQueryOff,&p->query,8)&&Readable(p->query,8);
}
static uint64_t swapWords(uint64_t v) { return (v << 32) | (v >> 32); }
bool canFallback(int result, bool submitted) {
    return !submitted && (result == 3 || result == 6);
}
int addItemTo(const Purse& p, uint32_t item, const uint64_t parent[2], uint32_t slotType, bool& submitted) {
    submitted = false;
    __try {
        if (!reinterpret_cast<ReadyFn>(g_base + kReadyRva)(p.id, p.storage)) return 1;
        const uint32_t none = *reinterpret_cast<const uint32_t*>(g_base + kNoTransactionRva);
        uint32_t transaction = none;
        SlotList slots;
        slots.capacity = 4;
        slots.count = 0;
        slots.data = slots.own;
        const bool found = reinterpret_cast<FindSlotsFn>(g_base + kFindSlotsRva)(p.query, item, 1, &slots, nullptr, nullptr) != 0;
        // Each slot entry: +0x00 the owner's GUID (16 bytes, the callback at 0x02EB8120 copies it there), +0x20 how many
        // fit, +0x30 the slot's type.
        // Only the owner asked for (its GUID with the words of each half swapped, as the search writes it): a part
        // booked into another owner's slot of the same type (the gun's own, or the unfitted standard base part's) is
        // kept but never seen on the gun (in game, 16 Dec).
        const uint64_t want[2] = {swapWords(parent[0]), swapWords(parent[1])};
        alignas(16) uint8_t slotCopy[kSlotSize] = {};
        uint32_t slotId = 0;
        int64_t slotFits = 0;
        if (!validList(slots)) { faulted=true; return 4; }
        for (uint32_t k = 0; found && k < slots.count && k < 256; ++k) {
            const uint8_t* slot = slots.data + k * kSlotSize;
            uint64_t owner[2];
            memcpy(owner, slot, 16);
            const uint32_t id = *reinterpret_cast<const uint32_t*>(slot + 0x30);
            const int64_t fits = *reinterpret_cast<const int64_t*>(slot + 0x20);
            const bool mine = (owner[0] == want[0] && owner[1] == want[1]) || (owner[0] == parent[0] && owner[1] == parent[1]);
            if (!id || (slotType && id != slotType)) continue;
            if (!mine || (slotId && slotFits >= fits)) continue;
            memcpy(slotCopy, slot, kSlotSize);
            slotId = id;
            slotFits = fits;
        }
        if (slots.data && slots.data != slots.own) reinterpret_cast<FreeFn>(g_base + kFreeRva)(slots.data);
        if (!slotId) {
            return 5;
        }
        // Its slot is full (a part already in it): a purchase can't book a second one there; the add request can (6).
        if (slotFits <= 0) return 6;
        Purse current{};
        if (!purse(&current) || !p.same(current)) return -2;
        uint64_t tx = reinterpret_cast<NewTransactionFn>(g_base + kNewTransactionRva)(p.query, kPayReason, 0, 0);
        if (!tx) return 2;
        alignas(16) uint8_t change[0x200] = {};
        alignas(16) uint8_t id[16];
        memcpy(id, reinterpret_cast<const void*>(g_base + kNoItemIdRva), 16);
        reinterpret_cast<MakeChangeFn>(g_base + kMakeChangeRva)(change, item, 1, slotCopy, slotId, 0, kPayReason, id, 0, 1);
        reinterpret_cast<AddChangeFn>(g_base + kAddChangeRva)(tx, change, 0);
        reinterpret_cast<FreeChangeFn>(g_base + kFreeChangeRva)(change);
        if (*reinterpret_cast<const uint32_t*>(tx + kTxChangesOff)) {
            // An empty receipt after commit is ambiguous. Do not submit twice.
            submitted = true;
            reinterpret_cast<CommitFn>(g_base + kCommitRva)(p.query, &transaction, &tx);
        } else
            (*reinterpret_cast<DeleteTransactionFn**>(tx))[3](tx, 1);
        return transaction != none ? 0 : 3;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        faulted=true;
        return 4;
    }
}

int slotOwners(const Purse& p, uint32_t item, uint32_t slotType, SlotOwner* out, int max) {
    int n = 0;
    __try {
        if (!reinterpret_cast<ReadyFn>(g_base + kReadyRva)(p.id, p.storage)) return -1;
        SlotList slots;
        slots.capacity = 4;
        slots.count = 0;
        slots.data = slots.own;
        const bool found = reinterpret_cast<FindSlotsFn>(g_base + kFindSlotsRva)(p.query, item, 1, &slots, nullptr, nullptr) != 0;
        if (!validList(slots)) { faulted=true; return -1; }
        for (uint32_t k = 0; found && k < slots.count && k < 256 && n < max; ++k) {
            const uint8_t* slot = slots.data + k * kSlotSize;
            const uint32_t id = *reinterpret_cast<const uint32_t*>(slot + 0x30);
            if (!id || (slotType && id != slotType)) continue;
            uint64_t owner[2];
            memcpy(owner, slot, 16);
            out[n].guid[0] = swapWords(owner[0]);
            out[n].guid[1] = swapWords(owner[1]);
            out[n].slot = id;
            out[n].fits = *reinterpret_cast<const int64_t*>(slot + 0x20);
            ++n;
        }
        if (slots.data && slots.data != slots.own) reinterpret_cast<FreeFn>(g_base + kFreeRva)(slots.data);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        faulted=true;
        return -1;
    }
    return n;
}
// ---- addItemAt (0.13.0): Maxello1's add request (pull request #122, examples/stash-bag-addon), carried with credit ----
// The build's add-item request takes a parent GUID and a slot; the engine builds and submits its own inventory
// transaction (its usual item and destination checks). Every RVA is checked against the game's bytes first; the
// inventory's mutex is held around it, as the engine does. Used where the slot search offers no slot of the gun's own.
struct AddRequestFields {
    uint32_t reason = 0xE4DF46D5u;  // joaat("default")
    uint32_t reserved[6] = {};
    uint32_t item = 0;
    int32_t quantity = 0;
    uint32_t parent[4] = {};
    uint32_t slot = 0;
    uint32_t flags = 0;
    uint32_t options = 0;
    uintptr_t additionalData = 0;  // at 0x40: options ends at 0x40, already 8-aligned (no padding before it)
};
static_assert(offsetof(AddRequestFields, quantity) == 0x20 && offsetof(AddRequestFields, parent) == 0x24 &&
              offsetof(AddRequestFields, slot) == 0x34 && offsetof(AddRequestFields, additionalData) == 0x40, "the add request's layout");
constexpr uint64_t kAddManager = 0x0A922BD8, kAddMutex = 0x0AAD44E0, kAddLock = 0x00004B40, kAddUnlock = 0x04D9DAB0;
constexpr uint64_t kAddFind = 0x00B44D50, kAddConstruct = 0x05A76220, kAddFill = 0x03EA46A0, kAddValidate = 0x03EA4B70;
constexpr uint64_t kAddThread = 0x055DB994, kAddSubmit = 0x0583D700, kAddSubmitImpl = 0x01B111B0, kAddDestroy = 0x00BFE920;
const Sig kAddSigs[] = {
    {uint32_t(kAddFind), {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8D, 0xB1, 0x00, 0x78}},
    {uint32_t(kAddConstruct), {0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x56, 0x57, 0x53, 0x48, 0x81, 0xEC}},
    {uint32_t(kAddFill), {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x50, 0x8B, 0x01, 0x48, 0x8D, 0x5C}},
    {uint32_t(kAddValidate), {0x48, 0x83, 0xEC, 0x28, 0x89, 0xCA, 0xB1, 0x01, 0xE8, 0xA3, 0x13, 0x01}},
    {uint32_t(kAddThread), {0x45, 0x33, 0xC0, 0x33, 0xC9, 0x41, 0x8D, 0x50, 0x02, 0xE9, 0x52, 0x1B}},
    {uint32_t(kAddSubmit), {0xE9, 0xAB, 0x3A, 0x2D, 0xFC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC}},
    {uint32_t(kAddSubmitImpl), {0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x81, 0xEC, 0x18, 0x02, 0x00, 0x00}},
    {uint32_t(kAddDestroy), {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48}},
    {uint32_t(kAddLock), {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x28}},
    {uint32_t(kAddUnlock), {0x48, 0x8B, 0x01, 0xFF, 0x49, 0x10, 0x75, 0x2A, 0x49, 0xB8, 0x00, 0x00}},
};
int guardedAddAt(int invId, uint32_t item, const uint64_t parent[2], uint32_t slot, int quantity) {
    __try {
        void* const mutex = reinterpret_cast<void*>(g_base + kAddMutex);
        reinterpret_cast<void (*)(void*)>(g_base + kAddLock)(mutex);
        int r = 1;
        __try {
            void* const manager = *reinterpret_cast<void* const*>(g_base + kAddManager);
            void* const inventory = manager ? reinterpret_cast<void* (*)(void*, int)>(g_base + kAddFind)(manager, invId) : nullptr;
            if (!inventory) {
                r = -1;
            } else {
                AddRequestFields f;
                memcpy(f.parent, parent, 16);
                f.item = item;
                f.quantity = quantity;
                f.slot = slot;
                if (reinterpret_cast<bool (*)(uint32_t)>(g_base + kAddValidate)(f.reason)) {
                    alignas(16) uint8_t request[0x200] = {};
                    reinterpret_cast<void (*)(void*)>(g_base + kAddConstruct)(request);
                    reinterpret_cast<void (*)(const AddRequestFields*, void*)>(g_base + kAddFill)(&f, request);
                    reinterpret_cast<void (*)()>(g_base + kAddThread)();  // the layer's title thread context (idempotent)
                    const uint32_t none = *reinterpret_cast<const uint32_t*>(g_base + kNoTransactionRva);
                    uint32_t id = none;
                    reinterpret_cast<void (*)(void*, uint32_t*, const void*, bool)>(g_base + kAddSubmit)(inventory, &id, request, false);
                    reinterpret_cast<void (*)(void*)>(g_base + kAddDestroy)(request);
                    r = id == none ? 1 : 0;
                }
            }
        } __finally {
            reinterpret_cast<void (*)(void*)>(g_base + kAddUnlock)(mutex);
        }
        return r;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        faulted=true;
        return 4;
    }
}

template<size_t N> bool match(const Sig (&sites)[N]){
    for(const auto& site:sites){
        uint8_t bytes[sizeof(site.b)]{};
        if(site.rva>kImageSize-sizeof(bytes)||!Peek(g_base+site.rva,bytes,sizeof(bytes))||
           std::memcmp(bytes,site.b,sizeof(bytes)))return false;
    }
    return true;
}
bool install(){
    faulted=false;
    active=match(kBankPaySigs);
    fallback=active&&match(kAddSigs);
    return active;
}
int findRoom(const SlotOwner*,int,uint64_t,uint64_t);
int fits(uint32_t item,uint32_t slot,uint64_t lo,uint64_t hi){
    Purse p{};
    if(!item||!slot||!(lo|hi)||!purse(&p))return -2;
    SlotOwner offers[256]{};
    int n=slotOwners(p,item,slot,offers,256);
    if(n<0)return -2;
    return findRoom(offers,n,lo,hi);
}
int findRoom(const SlotOwner* offers,int n,uint64_t lo,uint64_t hi){
    int best=-1;
    for(int i=0;i<n;++i){
        const auto& o=offers[i];
        if((o.guid[0]==lo&&o.guid[1]==hi)||(swapWords(o.guid[0])==lo&&swapWords(o.guid[1])==hi)){
            int count=o.fits<0?0:o.fits>INT32_MAX?INT32_MAX:int(o.fits);
            if(count>best)best=count;
        }
    }
    return best;
}
int add(uint32_t item,uint32_t slot,uint64_t lo,uint64_t hi){
    Purse p{};
    if(!item||!slot||!(lo|hi)||!purse(&p))return -2;
    const uint64_t guid[2]={lo,hi};
    bool submitted=false;
    int r=addItemTo(p,item,guid,slot,submitted);
    if(fallback&&canFallback(r,submitted)){
        Purse current{};
        if(!purse(&current)||!p.same(current))return -2;
        r=guardedAddAt(int(p.id),item,guid,slot,1);
    }
    return r;
}
}
