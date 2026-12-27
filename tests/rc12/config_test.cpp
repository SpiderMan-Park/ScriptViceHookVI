// SPDX-License-Identifier: GPL-3.0-or-later
// Pass a dedicated scratch directory to enable the worker/file tests.
// These tests use no game files, plugin DLLs, user settings or network.
#include <windows.h>
#include <intrin.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <chrono>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <condition_variable>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>
#define SHVI_LOG(...) std::fprintf(stderr,__VA_ARGS__)
#define SHVIX extern "C"
namespace shvi {
static std::mutex serviceMutex;
static bool servicesVisible=true;
namespace runner {enum class Family {None,Vodka};}
struct Stub {
    struct {bool Latched() const{return false;}} guard;
    struct {std::wstring shviDir=L"C:\\mock";} host;
    bool adapter{},portable{},viceHost{};
    std::wstring pluginDir;
    runner::Family family{runner::Family::Vodka};
};
static Stub stub;
static auto* g=&stub;
static std::string Narrow(const std::wstring& input){
    const int n=WideCharToMultiByte(CP_UTF8,0,input.data(),int(input.size()),nullptr,0,nullptr,nullptr);
    std::string out(size_t(n),'\0');
    if(n)WideCharToMultiByte(CP_UTF8,0,input.data(),int(input.size()),out.data(),n,nullptr,nullptr);
    return out;
}
static HMODULE ModuleOf(const void*){return GetModuleHandleW(nullptr);}
static bool KnownPlugin(HMODULE){return false;}
#include "../../src/core/vice_config.inc"
}
#define CHECK(expr) do {if(!(expr)){std::fprintf(stderr,"config check failed at %d: %s\n",__LINE__,#expr);return 1;}}while(false)
namespace cfg=shvi::vice_config;
int wmain(int argc,wchar_t** argv){
    std::string text="\xef\xbb\xbf; preserve\r\nVersion=17\r\n[Hero] ; keep this\r\n\tFoo = 1 ; A\r\nbar=2\r\nFoo = 4 ; B\r\n";
    CHECK(cfg::readValue(text,"","VERSION")=="17");
    CHECK(cfg::readValue(text,"heRO","foo")=="4");
    CHECK(cfg::edit(text,{"hero","foo",std::string("0x36")}));
    CHECK(text.ends_with("Foo = 4 ; B\r\n")==false&&text.ends_with("Foo = 0x36 ; B\r\n"));
    CHECK(cfg::edit(text,{"Hero","FOO",{}}));
    CHECK(text=="\xef\xbb\xbf; preserve\r\nVersion=17\r\n[Hero] ; keep this\r\nbar=2\r\n");
    CHECK(cfg::edit(text,{"new","名字",std::string("闪电")}));
    CHECK(cfg::readValue(text,"NEW","名字")=="闪电");
    CHECK(!cfg::edit(text,{"s","a=b",std::string("X")}));
    CHECK(!cfg::edit(text,{"s]","a",std::string("X")}));
    CHECK(!cfg::edit(text,{"s","a",std::string("X ;bad")}));
    CHECK(!cfg::edit(text,{"s","a",std::string("X\nbad=1")}));
    CHECK(!cfg::validUtf8("\xff")&&!cfg::validUtf8(std::string_view("x\0y",3)));
    CHECK(cfg::integer("-0x80000000")==INT_MIN&&!cfg::integer("3.0")&&!cfg::integer("1000x"));
    CHECK(cfg::decimal("-1.5e2",3)==-150&&cfg::decimal("0xF",0)==15&&cfg::decimal("NaN",2)==2);
    CHECK(cfg::decimal("+2.5",7)==2.5f&&cfg::decimal("+-2.5",7)==7);
    CHECK(cfg::boolean("off",1)==0&&cfg::boolean("True",0)==1&&cfg::boolean("other",1)==1);
    char buf[256]{};
    CHECK(cfg::copy("闪电",buf,5)==6&&std::string(buf)=="闪");
    CHECK(shvi::configGetString("bogus","key",nullptr,buf,1)==-1&&buf[0]==0);
    CHECK(shvi::configGetBool("bogus","key",TRUE)==TRUE&&!shvi::configSet("bogus","key","X"));
    CHECK(shvi::getLogPath(buf,sizeof buf)>0&&std::string(buf)=="C:\\mock\\shvi-vodka.log");
    shvi::g->viceHost=true;
    CHECK(shvi::getLogPath(buf,sizeof buf)>0&&std::string(buf)=="C:\\mock\\shvi-vice.log");
    shvi::g->viceHost=false;
    CHECK(cfg::allowed(L"Hero",L"hero.ini",false)&&cfg::allowed(L"Hero",L"Hero\\Effects\\sound.log",true));
    for(auto p:{L"Other.ini",L"Hero\\..\\other.ini",L"Hero\\NUL.ini",L"Hero\\CoM1.ini",L"Hero\\LPT\u00b2.ini",
                L"Hero\\foo.ini:ads",L"Hero\\manifest.ini",L"Hero\\ViceHook.ini",L"C:\\Hero.ini",
                L"\\\\?\\C:\\hero.ini",L"Hero\\data.\\a.ini",L"Hero\\x.exe",L"Hero.ini."})
        CHECK(!cfg::allowed(L"Hero",p,false));
    if(argc==2){
        namespace fs=std::filesystem;
        const auto dir=fs::absolute(fs::path(argv[1]))/(L"cfg-check-"+std::to_wstring(GetCurrentProcessId()));
        CHECK(fs::create_directory(dir));
        const auto ini=dir/L"Hero.ini",log=dir/L"Hero.log",old=dir/L"Hero.old.log",link=dir/L"Alias.ini";
        auto replace=[&](const std::string& s){std::ofstream out(ini,std::ios::binary|std::ios::trunc);out<<s;return out.good();};
        auto load=[](const fs::path& p){std::ifstream in(p,std::ios::binary);return std::string(std::istreambuf_iterator<char>(in),{});};
        CHECK(replace("[Hero]\r\nFoo = 1 ; comment\r\nOther=2\r\n"));
        {std::ofstream out(log,std::ios::binary);out<<std::string(cfg::maxLog+2,'x');CHECK(out.good());}
        {
            cfg::Store store;
            const auto path=ini.native();
            CHECK(store.get(path,"hero","foo")=="1"&&store.version(path)==0);
            CHECK(store.set(path,{"Hero","Foo",std::string("3")}));
            CHECK(store.get(path,"hero","foo")=="3");
            CHECK(replace("[Hero]\r\nFoo = 1 ; comment\r\nOther=22\r\n"));
            CHECK(store.line(log.native(),"one two"));
            CHECK(!store.line(log.native(),std::string(cfg::maxLog+1,'y')));
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            CHECK(store.get(path,"hero","other")=="22"&&store.version(path)==1);
            CHECK(store.get(path,"hero","foo")=="3");
            CHECK(store.set(path,{"Hero","New",std::string("5")}));
        }
        CHECK(load(ini)=="[Hero]\r\nFoo = 3 ; comment\r\nOther=22\r\nNew=5\r\n");
        CHECK(fs::file_size(old)==cfg::maxLog+2&&load(log).ends_with("] one two\r\n"));
        {
            cfg::Store reader;
            const auto path=ini.native();
            CHECK(reader.version(path)==0&&reader.get(path,"Hero","Foo")=="3");
            CHECK(replace("[Hero]\r\nFoo = 500\r\n"));
            for(int trial=0;trial<50&&reader.version(path)==0;++trial)
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            CHECK(reader.version(path)==1&&reader.get(path,"Hero","Foo")=="500");
            CHECK(fs::remove(ini));
            for(int trial=0;trial<50&&reader.version(path)==1;++trial)
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            CHECK(reader.version(path)==2&&!reader.get(path,"Hero","Foo"));
            CHECK(reader.set(path,{"Hero","Foo",std::string("7")}));
        }
        CHECK(load(ini)=="[Hero]\r\nFoo=7\r\n");
        CHECK(CreateHardLinkW(link.c_str(),ini.c_str(),nullptr)!=FALSE);
        {cfg::Store guard;CHECK(!guard.set(link.native(),{"Hero","Foo",std::string("77")}));}
        CHECK(fs::remove(link));
        CHECK(replace("\xff\xfe" "ab"));
        {cfg::Store guard;CHECK(!guard.set(ini.native(),{"Hero","Foo",std::string("77")}));}
        CHECK(fs::remove(ini)&&fs::remove(log)&&fs::remove(old)&&fs::remove(dir));
    }
    shvi::vice_config::shutdown();
    std::puts(argc==2?"config CPU, disk and worker checks passed":"config CPU checks passed");
    return 0;
}
