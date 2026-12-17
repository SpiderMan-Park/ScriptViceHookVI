// Test the DLL as a consumer, without linking to any of its implementation.
#include <shvi/services.h>
#include <shvi/resources.h>
#include <shvi/host.h>
#include "core/profiles.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string_view>
#include <thread>
#include <bit>
#include <atomic>
namespace fs=std::filesystem;
#define CHECK(x) do { if(!(x)) {std::fprintf(stderr,"FAIL %d %s\n",__LINE__,#x);std::exit(1);} }while(0)
static void Write(const fs::path& file,const char* text){
    std::ofstream stream(file,std::ios::binary);
    stream<<text;
    CHECK(stream.good());
}
static int Count(const wchar_t* module,const char* name) {
    auto m=GetModuleHandleW(module);
    CHECK(m);
    auto get=std::bit_cast<int(*)()>(GetProcAddress(m,name));
    CHECK(get);
    return get();
}
int wmain(int argc,wchar_t** argv) {
    CHECK(argc==4);
    using namespace shvi::profiles;
    const Profile next{"fixture","fixture",777,42000,0x8664,105,1};
    const std::array both{scarlett,next};
    const std::array dup{next,next};
    CHECK(Match(777,42000,0x8664,both)==&both[1]);
    CHECK(!Match(777,42000,0x8664) && !Match(777,42000,0x8664,dup));
    CHECK(!Match(scarlett.build,scarlett.bytes,0x14c));
    CHECK(!Match(scarlett.build,scarlett.bytes-1,0x8664));
    CHECK(Match(scarlett.build,scarlett.bytes,0x8664));
    const auto root=fs::absolute(argv[0]).parent_path()/
        ("session-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64()));
    CHECK(fs::create_directory(root));
    const auto dll=root/"ScriptHookVI.dll";
    const auto dir=root/"ScriptHookVI";
    const auto plugins=dir/"plugins", pack=dir/"packs"/"sample";
    CHECK(fs::create_directories(plugins) && fs::create_directories(pack));
    CHECK(fs::copy_file(argv[1],dll));
    Write(pack/"pack.json",R"({"format":1,"id":"sample","version":"1.0.0","files":{"ui/title":"text.txt"}})");
    Write(pack/"text.txt","sample");
    const auto add=[&](const char* name,const char* body,int binary=2){
        CHECK(fs::copy_file(argv[binary],plugins/(std::string(name)+".asi")));
        if(body)Write(plugins/(std::string(name)+".shvi.json"),body);
    };
    add("zowner",R"({"id":"primary","version":"1.0.0","capabilities":["host.portable","resources"]})");
    add("guest",R"({"api":"vise","id":"visit","dependencies":{"primary":"1.0.0"},"capabilities":["host.portable"]})",3);
    add("denied",R"({"id":"disabled","enabled":false,"capabilities":["host.portable"]})");
    add("wrong",R"({"id":"wrong","gameBuild":999,"capabilities":["host.portable"]})");
    add("extra",R"({"id":"extra","dependencies":{"primary":"*"},"capabilities":["host.portable"]})");
    add("needs",R"({"id":"needs","dependencies":{"extra":"*"},"capabilities":["host.portable"]})");
    add("legacy",nullptr);
    auto mod=LoadLibraryExW(dll.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    CHECK(mod);
    const auto* host=static_cast<const shvi_host_v1*>(shvi_find_service(SHVI_HOST_SERVICE,1));
    const auto* runtime=static_cast<const shvi_runtime_v1*>(shvi_find_service(SHVI_RUNTIME_SERVICE,1));
    CHECK(host && runtime && !shvi_find_service(SHVI_HOST_SERVICE,2) && !shvi_find_service("absent",1));
    CHECK(host->start(0)==SHVI_E_INVALID_ARG);
    shvi_session_v1 s{};
    CHECK(!runtime->session(&s) && s.state==SHVI_SESSION_IDLE);
    std::atomic_bool reading=true;
    std::thread poll([&]{
        while(reading){
            shvi_session_v1 copy{};
            shvi_plugin_v1 first{};
            CHECK(!runtime->session(&copy));
            runtime->has("claims");
            runtime->plugin(0,&first);
            std::this_thread::yield();
        }
    });
    for(auto build : {732u,733u}){
        CHECK(host->start(build)==SHVI_OK);
        CHECK(host->start(build)==SHVI_E_NOT_READY);
        CHECK(!runtime->session(&s) && s.build==build);
        bool skipped=false;
        for (uint32_t i=0;i<s.accepted+s.rejected;i++){
            shvi_plugin_v1 p{};
            CHECK(!runtime->plugin(i,&p));
            std::printf("%s: %d %s\n",p.file,p.result,p.reason);
            if(!std::strcmp(p.id,"needs") && std::strstr(p.reason,"Dependency did not start"))skipped=true;
        }
        CHECK(skipped && s.accepted==2 && s.rejected==5 && !s.natives);
        CHECK(!GetModuleHandleW(L"needs.asi") && !GetModuleHandleW(L"legacy.asi"));
        std::thread other([&]{CHECK(host->tick(SHVI_HOST_OFFLINE,1)==SHVI_E_NOT_READY);});
        other.join();
        for(int i=0;i<29;i++)CHECK(host->tick(SHVI_HOST_OFFLINE,1)==SHVI_E_NOT_READY);
        CHECK(Count(L"guest.asi","guest_ticks")==0);
        CHECK(host->tick(SHVI_HOST_OFFLINE,0)==SHVI_E_NOT_READY);
        for(int i=0;i<8;i++)CHECK(host->tick(SHVI_HOST_OFFLINE,1)==SHVI_OK);
        CHECK(host->tick(SHVI_HOST_UNKNOWN,1)==SHVI_E_NOT_READY);
        CHECK(Count(L"guest.asi","guest_ticks")==8 && Count(L"zowner.asi","fixture_ticks")==8);
        CHECK(!runtime->session(&s) && s.state==SHVI_SESSION_PAUSED && s.ticks==8);
        CHECK(host->stop()==SHVI_OK);
        CHECK(!GetModuleHandleW(L"guest.asi") && !GetModuleHandleW(L"zowner.asi"));
    }
    CHECK(host->start(732)==SHVI_OK);
    CHECK(host->tick(SHVI_HOST_TRANSITION,0)==SHVI_E_BLOCKED);
    CHECK(host->tick(SHVI_HOST_OFFLINE,1)==SHVI_E_BLOCKED);
    CHECK(host->stop()==SHVI_OK && host->start(732)==SHVI_E_BLOCKED);
    reading=false;
    poll.join();
    CHECK(FreeLibrary(mod));
    std::puts("PASS: isolated plugin sessions, manifests, VISE guest, data reads, claims and mode guard");
}
