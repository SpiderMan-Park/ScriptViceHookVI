// Exercise the automatic directory layout in a fixture with no plugins or title.
#include <windows.h>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace fs = std::filesystem;

int wmain(int argc, wchar_t** argv) {
    if (argc != 2) return 2;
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
        if (text.find("no game hooks installed") == std::string::npos) continue;
        if (!count || count() != 0 || !fs::is_directory(plugins)) return 7;
        std::puts("PASS: empty synthetic host creates the private plugin directory and stays idle");
        return 0;
    }
    std::fputs("Automatic startup did not report an idle host in time.\n", stderr);
    return 8;
}
