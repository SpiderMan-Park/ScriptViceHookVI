// Test the DLL as a consumer, without linking to any of its implementation.
#include <shvi/services.h>
#include <shvi/resources.h>
#include <shvi/mount.h>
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
#include <psapi.h>
#include <algorithm>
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
struct Usage {
    DWORD handles{};
    SIZE_T bytes{};
};
static Usage SampleUsage() {
    PROCESS_MEMORY_COUNTERS_EX stats{};
    stats.cb=sizeof(stats);
    DWORD handles{};
    CHECK(GetProcessHandleCount(GetCurrentProcess(),&handles));
    CHECK(GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&stats),sizeof(stats)));
    return {handles,stats.PrivateUsage};
}
static void CheckMount(const shvi_runtime_v1* runtime,uint32_t build) {
    const auto* m=static_cast<const shvi_mount_v1*>(shvi_find_service(SHVI_MOUNT_SERVICE,1));
    CHECK(m && m->size==sizeof(*m) && m->abi_major==1);
    shvi_mount_summary_v1 s{};
    CHECK(!m->summary(&s) && s.game_build==build);
    shvi_mount_info_v1 e{};
    if (build!=732) {
        CHECK(!runtime->has("mount") && s.scan_status==SHVI_MOUNT_E_BUILD && !s.file_count);
        CHECK(m->entry(0,&e)==SHVI_MOUNT_E_BUILD);
        return;
    }
    CHECK(runtime->has("mount") && !s.scan_status && s.file_count==1 && s.stream_count==1);
    CHECK(!m->find("stream/demo.zdd",&e) && e.bytes==6 && e.generation==s.generation);
    static uint64_t previous{};
    char text[8]{};
    uint32_t count=1;
    CHECK(m->read(e.path,previous,0,text,sizeof(text),&count)==SHVI_MOUNT_E_STALE && !count);
    CHECK(!m->read(e.path,s.generation,0,text,sizeof(text),&count));
    CHECK(count==6 && !std::memcmp(text,"sample",6));
    previous=s.generation;
}
static void Soak(const shvi_host_v1* host,const shvi_runtime_v1* runtime,unsigned seconds) {
    const auto* resources=static_cast<const shvi_resources_v1*>(shvi_find_service(SHVI_RESOURCES_SERVICE,1));
    CHECK(resources && seconds>=1 && seconds<=86400);
    const auto start=GetTickCount64();
    const auto finish=start+seconds*1000ull;
    unsigned cycles=0;
    unsigned long long total=0;
    Usage first{},peak{},last{};
    do {
        CHECK(host->start(732+cycles%2)==SHVI_OK);
        CheckMount(runtime,732+cycles%2);
        shvi_session_v1 state{};
        CHECK(!runtime->session(&state) && state.accepted==2 && state.rejected==5);
        for (unsigned i=0;i<29;++i) CHECK(host->tick(SHVI_HOST_OFFLINE,1)==SHVI_E_NOT_READY);
        const auto segment=std::min(finish,GetTickCount64()+5000ull);
        int ticks=0;
        do {
            for (int i=0;i<64;++i) CHECK(host->tick(SHVI_HOST_OFFLINE,1)==SHVI_OK);
            ticks+=64;
            CHECK(!runtime->session(&state) && state.state==SHVI_SESSION_ACTIVE && state.ticks==ticks);
            shvi_resource_info_v1 entry{};
            uint32_t count{};
            char text[8]{};
            CHECK(!resources->find("ui/title",&entry));
            CHECK(!resources->read(entry.key,entry.generation,0,text,sizeof(text),&count));
            CHECK(count==6 && !std::memcmp(text,"sample",6));
            Sleep(10);
        } while (GetTickCount64()<segment);
        CHECK(host->tick(SHVI_HOST_UNKNOWN,1)==SHVI_E_NOT_READY);
        CHECK(Count(L"guest.asi","guest_ticks")==ticks && Count(L"zowner.asi","fixture_ticks")==ticks);
        CHECK(!host->stop() && !GetModuleHandleW(L"guest.asi") && !GetModuleHandleW(L"zowner.asi"));
        CHECK(!runtime->session(&state) && state.state==SHVI_SESSION_IDLE);
        last=SampleUsage();
        if(!cycles) first=last;
        peak.handles=std::max(peak.handles,last.handles);
        peak.bytes=std::max(peak.bytes,last.bytes);
        total+=ticks;
        ++cycles;
        if(cycles==1 || cycles%6==0) {
            std::printf("cycles=%u ticks=%llu handles=%lu private=%zu\n",cycles,total,last.handles,last.bytes);
            std::fflush(stdout);
        }
    } while (GetTickCount64()<finish);
    std::printf("elapsed_ms=%llu cycles=%u ticks_per_plugin=%llu handles=%lu/%lu/%lu private=%zu/%zu/%zu\n",
        GetTickCount64()-start,cycles,total,first.handles,peak.handles,last.handles,first.bytes,peak.bytes,last.bytes);
    CHECK(last.handles<=first.handles+4 && last.bytes<=first.bytes+16*1024*1024);
    std::puts("PASS: portable host endurance, callback counts, data reads and teardown");
}
int wmain(int argc,wchar_t** argv) {
    CHECK(argc==4 || argc==5);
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
    CHECK(fs::create_directories(dir/"Mount"/"stream"));
    Write(dir/"Mount"/"stream"/"demo.zdd","sample");
    Write(dir/"receipt.json",R"({"game_build":732,"files":1,"stream":1,"total_bytes":6,"title_id":null,
        "external_required":0,"external_verified":0,"compared":0,"staged":true,"runtime_verified":false,
        "entries":[{"path":"stream/demo.zdd","bytes":6,"owners":["demo"],
        "sha256":"af2bdbe1aa9b6ec1e2ade1d694f41fc71a831d0268e9891562113d8a62add1bf"}]})");
    const auto add=[&](const char* name,const char* body,int binary=2){
        CHECK(fs::copy_file(argv[binary],plugins/(std::string(name)+".asi")));
        if(body)Write(plugins/(std::string(name)+".shvi.json"),body);
    };
    add("zowner",R"({"id":"primary","version":"1.0.0","gameBuilds":[732,733],"capabilities":["host.portable","resources"]})");
    add("guest",R"({"api":"vise","id":"visit","dependencies":{"primary":"1.0.0"},"capabilities":["host.portable"]})",3);
    add("denied",R"({"id":"disabled","enabled":false,"capabilities":["host.portable"]})");
    add("wrong",R"({"id":"primary","gameBuild":999,"capabilities":["host.portable"]})");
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
    if(argc==5) {
        Soak(host,runtime,static_cast<unsigned>(_wtoi(argv[4])));
        CHECK(FreeLibrary(mod));
        return 0;
    }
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
        CheckMount(runtime,build);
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
