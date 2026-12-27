// Feed four non-executable JSON files to the very same planner as the DLL.
#include "core/plugin_plan.h"
#include "core/plugin_capabilities.h"
#include <algorithm>
#include <cassert>
#include <cstdio>

using namespace shvi::plugins;
static bool has(const std::vector<Entry>& rows,const char* id){
    return std::any_of(rows.begin(),rows.end(),[&](const Entry& e){return e.id==id;});
}
int wmain(int argc,wchar_t** argv){
    assert(argc==2);
    const std::vector<std::wstring> names{L"FlashVI.asi",L"BridgeCanvas.asi",L"SuperHeroMenu.asi",L"Legacy.asi"};
    const auto plan=[&](const Host& host){
        return BuildPlan(argv[1],names,host);
    };
    for(const auto* runner:{"larp","vodka"}){
        Host native{1,18,1794606036u,Capabilities(runner,true,false,false,true,true),true};
        auto own=plan(native);
        assert(own.load.size()==3 && has(own.load,"test.classic") && has(own.load,"hero.flashvi"));
        assert(has(own.rejected,"test.canvas"));
        const auto pos=[&](const char* id){return std::find_if(own.load.begin(),own.load.end(),
            [&](const Entry& e){return e.id==id;});};
        assert(pos("superhero.menu")<pos("hero.flashvi"));
        native.abiMinor=14; // isolate the ABI check, keeping all other capabilities identical
        auto old=plan(native);
        assert(old.load.size()==1 && has(old.load,"test.classic"));
        assert(has(old.rejected,"hero.flashvi") && has(old.rejected,"superhero.menu"));
        native.abiMinor=18;
        native.capabilities=Capabilities(runner,true,false,false,true,false);
        assert(!has(plan(native).load,"hero.flashvi"));
    }
    Host guest{1,18,1794606036u,Capabilities("vicehook",false,false,true,true,true),false};
    auto shared=plan(guest);
    assert(shared.load.size()==2 && has(shared.load,"test.canvas") && has(shared.load,"test.classic"));
    assert(has(shared.rejected,"hero.flashvi") && has(shared.rejected,"superhero.menu"));
    guest.gameBuild=1;
    assert(plan(guest).load.empty());
    std::puts("PASS actual manifests: native 1.18 plan and dependency order, reject 1.14 and missing services, separate host.canvas opt-in, build mismatch.");
}
