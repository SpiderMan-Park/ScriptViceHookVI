// Exercise the automatic directory layout in a fixture with no plugins or title.
#include <windows.h>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace fs = std::filesystem;

// runner_boot.py supplies an isolated, empty native mods layout. An unrelated
// process, wrong path or second DLL must unload after our release.
static int checkPlacement(const wchar_t* path, bool owner, const wchar_t* duplicate = nullptr) {
    HMODULE module = LoadLibraryExW(path, nullptr,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!module || !FreeLibrary(module)) return 20;
    if (duplicate && checkPlacement(duplicate, false)) return 23;
    const auto start = GetTickCount64();
    while (GetTickCount64() - start < 5000) {
        if (!GetModuleHandleW(path)) return owner ? 21 : 0;
        if (owner) {
            const auto log = fs::path(path).parent_path() / L"ScriptHookVI/shvi.log";
            std::ifstream input(log);
            const std::string text((std::istreambuf_iterator<char>(input)), {});
            if (text.find("no game hooks installed") != std::string::npos ||
                text.find("Safe mode:") != std::string::npos) return 0;
        }
        Sleep(10);
    }
    return 22;
}

int wmain(int argc, wchar_t** argv) {
    if (argc == 3 || argc == 4) {
        if (std::wstring(argv[1]) == L"--ignore") return checkPlacement(argv[2], false);
        if (std::wstring(argv[1]) == L"--owner") {
            return checkPlacement(argv[2], true, argc == 3 ? nullptr : argv[3]);
        }
    }
    if (argc != 2 && argc != 3) return 2;
    const bool safe=argc==3 && std::wstring(argv[2])==L"safe";
    const auto binary = fs::absolute(argv[0]).lexically_normal();
    if (binary.filename() != L"larp.exe" || binary.parent_path().filename() != L"bin") return 2;
    const auto root = binary.parent_path().parent_path() / L"mods";
    const auto local = root / L"ScriptHookVI";
    const auto plugins = local / L"plugins";
    fs::create_directories(root);

    // Refuse a populated layout. The only file we copy is the DLL built by this project.
    if (fs::exists(root / L"shvi") || fs::exists(local / L"hot_reload.on") ||
        (fs::exists(plugins) && !fs::is_empty(plugins))) {
        std::fputs("The synthetic layout must not contain plugins or configuration.\n", stderr);
        return 3;
    }
    if(safe){
        fs::create_directories(local);
        if(!std::ofstream(local / "safe_mode.on",std::ios::app))return 4;
    }
    const auto log = local / L"shvi.log";
    if (fs::exists(log) && !std::ofstream(log, std::ios::trunc)) return 4;
    const auto dll = root / L"ScriptHookVI.dll";
    if (!CopyFileW(argv[1], dll.c_str(), FALSE)) return 5;
    HMODULE module = LoadLibraryExW(dll.c_str(), nullptr,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!module) return 6;
    auto count = reinterpret_cast<int (*)()>(GetProcAddress(module, "getPluginCount"));
    const auto start = GetTickCount64();
    while (GetTickCount64() - start < 5000) {
        Sleep(50);
        std::ifstream input(log);
        const std::string text((std::istreambuf_iterator<char>(input)), {});
        if (text.find(safe ? "Safe mode:" : "no game hooks installed") == std::string::npos) continue;
        if (!count || count() != 0 || !fs::is_directory(plugins)) return 7;
        std::puts(safe ? "PASS: safe mode stops startup" : "PASS: empty host stays idle");
        return 0;
    }
    std::fputs("Automatic startup did not report an idle host in time.\n", stderr);
    return 8;
}
