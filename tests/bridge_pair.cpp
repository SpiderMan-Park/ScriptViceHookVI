// Run only against the two trusted SDK bridge builds on a Windows x64 test machine.
// argv[1] is the runtime DLL and argv[2] is the extracted SDK bridges directory.
#include <shvi/services.h>
#include <shvi/host.h>
#include <shvi/shvi.h>
#include <filesystem>
#include <fstream>
#include <cstdio>
#include <cstdlib>

namespace fs=std::filesystem;
#define CHECK(expr) do { if(!(expr)) {std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expr);return 1;} } while(0)

int wmain(int argc,wchar_t** argv) {
    CHECK(argc==3);
    const auto base=fs::current_path()/("bridge-pair-"+std::to_string(GetCurrentProcessId())+"-"+
                                        std::to_string(GetTickCount64()));
    CHECK(fs::create_directory(base));
    const auto dir=base/"ScriptHookVI"/"plugins";
    CHECK(fs::create_directories(dir));
    const auto dll=base/"ScriptHookVI.dll";
    CHECK(fs::copy_file(argv[1],dll));
    for(const auto file:{"lua/LuaBridge.asi","lua/LuaBridge.lua","csharp/CSharpBridge.asi",
                         "csharp/CSharpBridge.Managed.dll","csharp/CSharpBridge.Managed.runtimeconfig.json"}) {
        const auto path=fs::path(argv[2])/file;
        CHECK(fs::copy_file(path,dir/path.filename()));
    }
    for(const auto name:{"LuaBridge","CSharpBridge"}) {
        std::ofstream sidecar(dir/(std::string(name)+".shvi.json"));
        sidecar << R"({"gameBuilds":[732,733],"capabilities":["host.portable","script_tick"]})";
        CHECK(sidecar.good());
    }
    auto module=LoadLibraryExW(dll.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    CHECK(module);
    const auto* host=static_cast<const shvi_host_v1*>(shvi_find_service(SHVI_HOST_SERVICE,1));
    const auto* rt=static_cast<const shvi_runtime_v1*>(shvi_find_service(SHVI_RUNTIME_SERVICE,1));
    CHECK(host && rt);
    for(auto key:{732u,733u}) {
        CHECK(host->start(key)==SHVI_OK);
        shvi_session_v1 session{};
        CHECK(rt->session(&session)==SHVI_OK && session.accepted==2 && session.rejected==0);
        CHECK(!rt->has("natives") && !rt->has("present"));
        for(int i=0;i<29;++i)CHECK(host->tick(SHVI_HOST_OFFLINE,1)==SHVI_E_NOT_READY);
        for(int i=0;i<60000;++i)CHECK(host->tick(SHVI_HOST_OFFLINE,1)==SHVI_OK);
        CHECK(rt->session(&session)==SHVI_OK && session.ticks==60000 && session.build==key);
        CHECK(host->stop()==SHVI_OK);
        CHECK(!GetModuleHandleW(L"LuaBridge.asi") && !GetModuleHandleW(L"CSharpBridge.asi"));
        std::printf("PASS build %u: both SDK bridges, 60000 active host ticks, clean ASI unload\n",key);
    }
    CHECK(FreeLibrary(module));
    return 0;
}
