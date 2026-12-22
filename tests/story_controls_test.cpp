// SPDX-License-Identifier: GPL-3.0-or-later
// Actual profile adapters, local data only. No game services or executable code fixtures.
#include "core/pe.h"
#include <cstdio>
#include <cstdlib>
#define SHVI_LOG(...) ((void)0)
#include "../third_party/story/wallet.h"
namespace shvi {
thread_local void* t_tickThread=nullptr;
#include "../third_party/story/scenes.inc"
#include "../third_party/story/inventory.inc"
#include "../third_party/story/options.inc"
}
#define MUST(x) do { if(!(x)){std::fprintf(stderr,"story_controls:%d %s\n",__LINE__,#x);return 1;} }while(false)
int main(){
    using namespace shvi;
    using namespace options42;
    uint8_t fast=0;
    float level=-.01f;
    story_scene::scenes::g_fn.opening=reinterpret_cast<uintptr_t>(&fast);
    snowLevel=&level;
    MUST(opening(1)==-1&&fast==0&&snow(900)==-2&&level<0);
    MUST(inventory42::fits(7,8,1,1)==-2&&inventory42::add(7,8,1,1)==-2);
    t_tickThread=&fast;
    MUST(opening(1)==1&&fast==1&&opening(-1)==1&&opening(2)==-1&&fast==1&&opening(0)==0);
    MUST(snow(-2)==-1&&snow(400)==400&&snow(1001)==-2&&snow(-2)==400);
    MUST(snow(1000)==1000&&snow(-1)==-1&&level<0);
    alignas(16) uint64_t item[12]{};
    alignas(16) int64_t entries[4]={20000,21,30000,40};
    item[1]=gta6::kwallet::kMoneyItem;
    item[8]=reinterpret_cast<uintptr_t>(entries);item[9]=2;
    const auto at=reinterpret_cast<uintptr_t>(item);
    MUST(changeCashLimit(at,-1)==0&&entries[0]==20000);
    MUST(changeCashLimit(at,1)==1&&entries[0]==99999999&&entries[2]==30000);
    MUST(changeCashLimit(at,0)==0&&entries[0]==20000);
    entries[2]=20000;
    MUST(changeCashLimit(at,1)==-1&&entries[0]==20000&&entries[2]==20000);
    item[9]=1025;MUST(changeCashLimit(at,1)==-1);
    item[9]=1;item[1]=0;MUST(changeCashLimit(at,1)==-1&&entries[0]==20000);
    constexpr uint64_t lo=0x8000000031231111ull,hi=0xC3210123456789abull;
    inventory42::SlotOwner offers[]={{{lo,hi},123,0},{{lo,hi+1},123,6},
        {{inventory42::swapWords(lo),inventory42::swapWords(hi)},123,4}};
    MUST(inventory42::findRoom(offers,3,lo,hi)==4);
    MUST(inventory42::findRoom(offers,2,lo,hi)==0);
    MUST(inventory42::findRoom(offers,3,lo+2,hi)==-1);
    MUST(inventory42::canFallback(3,false)&&inventory42::canFallback(6,false));
    MUST(!inventory42::canFallback(3,true)&&!inventory42::canFallback(6,true));
    MUST(!inventory42::canFallback(-2,false)&&!inventory42::canFallback(4,false));
    inventory42::Purse purse{1,2,3,4};
    auto moved=purse;
    ++moved.storage;
    MUST(purse.same(purse)&&!purse.same(moved));
    inventory42::SlotList slots{};
    slots.capacity=4;slots.count=4;slots.data=slots.own;
    MUST(inventory42::validList(slots));
    slots.count=5;slots.capacity=8;
    MUST(!inventory42::validList(slots));
    slots.count=2;slots.capacity=1;
    MUST(!inventory42::validList(slots));
    {
        using namespace gta6::kwallet;
        alignas(16) uint64_t def[]{0,kMoneyItem}, a[8]{}, b[8]{};
        const auto definition=reinterpret_cast<uintptr_t>(def);
        a[7]=b[7]=definition;
        a[3]=100;b[3]=50;
        StackEdit edits[]{{reinterpret_cast<uintptr_t>(a),definition,100,70},
                          {reinterpret_cast<uintptr_t>(b),definition,50,10}};
        MUST(ApplyStacks(edits,2)==Ok&&a[3]==70&&b[3]==10);
        MUST(RestoreStacks(edits,2)&&a[3]==100&&b[3]==50);
        b[3]=49;
        MUST(ApplyStacks(edits,2)==Invalid&&a[3]==100&&b[3]==49);
        b[3]=50;
        MUST(ApplyStacks(edits,2)==Ok);
        b[3]=21;
        MUST(!RestoreStacks(edits,2)&&a[3]==100&&b[3]==21);
        edits[1]=edits[0];
        MUST(ApplyStacks(edits,2)==Invalid&&a[3]==100);
        def[1]=0;
        MUST(!ChangeStack(edits[0],false)&&a[3]==100);
    }
    {
        using namespace story_scene::scenes;
        alignas(16) uintptr_t manager[3]{};
        uintptr_t pointer=reinterpret_cast<uintptr_t>(manager);
        int locks=0;
        g_fn.manager=reinterpret_cast<uintptr_t>(&pointer);
        g_fn.lock=reinterpret_cast<uintptr_t>(&locks);
        g_fn.readLockEnter=[](uintptr_t*,uintptr_t p){++*reinterpret_cast<int*>(p);};
        g_fn.readLockLeave=[](uintptr_t p){--*reinterpret_cast<int*>(p);};
        MUST(Playing()==0&&SkipAll()==0&&locks==0);
        manager[1]=65;
        MUST(Playing()==-1&&SkipAll()==-1&&locks==0);
        pointer=0;
        MUST(Playing()==-1&&SkipAll()==-1&&locks==0);
        g_fn={};
    }
    MUST(!installSnow({})&&!installWallet({})&&snow(500)==-2&&wallet(1)==-1);
    std::puts("Story controls passed / thread / wallet rollback / scene errors / snow / GUID ranking / single submission");
}
