// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../src/core/vice_requirements.h"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;
namespace requirements = shvi::vice_requirements;
namespace detail = requirements::detail;
#define CHECK(condition) do {if (!(condition)) {std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #condition); std::abort();}} while (false)

// This executable supplies one inert public target. Never load a plugin or a DLL.
extern "C" __declspec(dllexport) void scriptRegister(HMODULE, void (*)()) {}

static std::string fakeForwarder() {
    std::string bytes(1024,'\0');
    auto put = [&](std::size_t off, const auto& value) {
        CHECK(off+sizeof(value) <= bytes.size());
        std::memcpy(bytes.data()+off, &value, sizeof(value));
    };
    IMAGE_DOS_HEADER dos{};
    dos.e_magic=IMAGE_DOS_SIGNATURE;
    dos.e_lfanew=96;
    put(0,dos);
    IMAGE_NT_HEADERS64 nt{};
    nt.Signature=IMAGE_NT_SIGNATURE;
    nt.FileHeader.Machine=IMAGE_FILE_MACHINE_AMD64;
    nt.FileHeader.NumberOfSections=1;
    nt.FileHeader.Characteristics=IMAGE_FILE_DLL;
    nt.FileHeader.SizeOfOptionalHeader=sizeof(IMAGE_OPTIONAL_HEADER64);
    nt.OptionalHeader.Magic=IMAGE_NT_OPTIONAL_HDR64_MAGIC;
    nt.OptionalHeader.NumberOfRvaAndSizes=1;
    nt.OptionalHeader.DataDirectory[0]={4096,256};
    put(96,nt);
    IMAGE_SECTION_HEADER s{};
    s.VirtualAddress=4096;
    s.PointerToRawData=512;
    s.Misc.VirtualSize=s.SizeOfRawData=512;
    put(96+sizeof(nt),s);
    IMAGE_EXPORT_DIRECTORY e{};
    e.NumberOfNames=e.NumberOfFunctions=1;
    e.AddressOfFunctions=4096+48;
    e.AddressOfNames=4096+52;
    e.AddressOfNameOrdinals=4096+56;
    put(512,e);
    put(512+48,DWORD{4096+128});
    put(512+52,DWORD{4096+64});
    put(512+56,WORD{0});
    put(512+64,"scriptRegister");
    put(512+128,"ScriptHookVI.scriptRegister");
    return bytes;
}

int main() {
    auto invalid=[](std::string_view bytes) {
        detail::Needs n;
        return !detail::parse(bytes,n).empty();
    };
    detail::Needs needs;
    CHECK(detail::parse("\xef\xbb\xbf; fixture\r\n[Plugin]\r\nMin_ViceHook = 0.35\r\n"
        "exports=\"scriptRegister, drawText\"\ntools = test.exe\ngithub = ignored/metadata\n"
        "[unrelated]\nexports=notRelevant\n",needs).empty());
    CHECK(needs.minimum==0x002300 && needs.exports.size()==2 && needs.tools.size()==1);
    auto all=detail::evaluate(needs, [](const auto& name){return name=="scriptRegister";}, [](auto){return false;});
    CHECK(all.find("0.35.0")!=all.npos && all.find("drawText")!=all.npos &&
          all.find("test.exe")!=all.npos && all.find("scriptRegister")==all.npos);
    for (const char* version: {"1","-1.2","0.+1","0.0.","1.2.3.4","0.0.256","256.0.0","0.35foo","0.0.0 #x"})
        CHECK(invalid(std::string("[plugin]\nmin_vicehook=")+version));
    for (const char* bad: {"","[no]\na=b","[plugin]\n[plugin]","[plugin]\nMin_ViceHook=0.0\nmin_vicehook=0.1",
         "[plugin]\nexport=mistyped","[plugin]\nexports=a,,b","[plugin]\nexports=scriptRegister*",
         "[plugin]\ntools=..\\name.exe","[plugin]\ntools=\\\\server\\tool.exe","[plugin]\ntools=C:\\tool.exe",
         "[plugin]\ntools=bad:stream","[plugin]\ntools=LPT1.exe","[plugin]\ntools=CON .exe","[plugin]\ntools=name.",
         "[plugin]\nexports=a\xff"}) CHECK(invalid(bad));
    CHECK(invalid(std::string("[plugin]\nexports=ok")+'\0'+"bad"));
    CHECK(invalid(std::string("[plugin]\ntools=")+std::string(2048,'a')));
    CHECK(invalid(std::string("[plugin]\n;")+std::string(65536,'a')));
    std::string many="[plugin]\nexports=a";
    for(int i=1;i<128;++i) many+=",a";
    CHECK(!invalid(many) && invalid(many+",a"));
    std::wstring wide=L"[plugin]\nmin_vicehook=0.0.0";
    std::string utf16("\xff\xfe",2);
    utf16.append(reinterpret_cast<const char*>(wide.data()),wide.size()*sizeof(wchar_t));
    CHECK(!invalid(utf16) && invalid(utf16+"x"));

    wchar_t path[1024]{};
    const DWORD n=GetModuleFileNameW(nullptr,path,1024);
    CHECK(n && n<1024);
    auto root=fs::path(path).parent_path()/(L"manifest-fixture-"+std::to_wstring(GetCurrentProcessId()));
    CHECK(fs::create_directory(root));
    const auto ini=root/L"test.one.manifest.ini";
    const auto dll=root/L"ViceHook.dll";
    const auto exe=root/L"shvi-synthetic-tool.exe";
    const auto link=root/L"twin";
    auto write=[](const fs::path& file,std::string_view data) {
        std::ofstream stream(file,std::ios::binary);
        CHECK(stream.write(data.data(),static_cast<std::streamsize>(data.size())));
        stream.close(); CHECK(stream);
    };
    auto test=[&]{return requirements::check(root.wstring(),L"test.one.ASI");};
    CHECK(test().empty());
    CHECK(!requirements::check(root.wstring(),L"..\\test.one.asi").empty());
    CHECK(!requirements::check(L"\\\\invalid\\share",L"test.asi").empty());
    CHECK(!requirements::check(root.wstring()+L"\\..",L"test.asi").empty());
    write(ini,"[plugin]\nmin_vicehook=0.0");
    CHECK(test().empty());
    write(ini,"[plugin]\nmin_vicehook=0.0.1");
    CHECK(!test().empty());
    write(ini,"[plugin]\nmin_vicehook=0.35\nexports=scriptRegister\ntools=shvi-synthetic-tool.exe");
    const auto missing=test();
    CHECK(missing.find("0.35.0")!=missing.npos && missing.find("scriptRegister")!=missing.npos &&
          missing.find("shvi-synthetic-tool.exe")!=missing.npos && missing.find("ViceHook.dll")!=missing.npos);
    write(ini,"[plugin]\nexports=scriptRegister");
    CHECK(!test().empty());
    CHECK(requirements::check(root.wstring(),L"test.one.asi",GetModuleHandleW(nullptr)).empty());
    auto image=fakeForwarder();
    write(dll,image);
    CHECK(test().empty());
    write(ini,"[plugin]\nexports=ScriptRegister");
    CHECK(!test().empty());
    write(ini,"[plugin]\nexports=scriptRegister");
    image[512+128]='X';
    write(dll,image);
    CHECK(!test().empty());
    write(dll,"not a PE");
    CHECK(!test().empty());
    write(ini,"[plugin]\ntools=shvi-synthetic-tool.exe");
    CHECK(!test().empty());
    write(exe,"inert synthetic data");
    CHECK(test().empty());
    CHECK(CreateHardLinkW(link.c_str(),ini.c_str(),nullptr));
    CHECK(!test().empty());
    CHECK(fs::remove(link));
    write(ini,std::string(65537,'a'));
    CHECK(!test().empty());
    CHECK(fs::remove(ini) && fs::create_directory(ini));
    CHECK(!test().empty());
    CHECK(fs::remove(ini) && fs::remove(exe) && fs::remove(dll) && fs::remove(root));
    std::puts("PASS requirements: strict INI, version, exports, paths, tools, synthetic forwarding table");
}
