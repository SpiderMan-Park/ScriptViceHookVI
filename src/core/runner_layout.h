// Match the native mod loader's process and directory together. The attach path
// runs under the Windows loader lock. Keep it allocation-free and do no file I/O.
#pragma once
#include <windows.h>
#include <string_view>

namespace shvi::runner {
using Path = std::wstring_view;
inline constexpr DWORD kPathCapacity = 1024;
enum class Family { None, Larp, Vodka, Darner, Victory };
enum class Location { None, Adjacent, Parent, AppData, Home, Extra };
struct Placement {
    Family family{};
    Location location{};
    explicit operator bool() const noexcept { return family != Family::None; }
};

// Only a verified native mods placement can reach the Scarlett resource path.
// Family is independent of the title identity and plugin capability checks.
inline constexpr bool SupportsGameMount(Family family) noexcept {
    return family == Family::Larp || family == Family::Vodka;
}

inline const char* Name(Family family) noexcept {
    switch (family) {
    case Family::Larp: return "larp";
    case Family::Vodka: return "vodka";
    case Family::Darner: return "darner";
    case Family::Victory: return "victory";
    default: return "unknown";
    }
}

inline const char* Name(Location location) noexcept {
    switch (location) {
    case Location::Adjacent: return "adjacent";
    case Location::Parent: return "parent";
    case Location::AppData: return "appdata";
    case Location::Home: return "home";
    case Location::Extra: return "extra";
    default: return "unknown";
    }
}

inline bool Same(Path a, Path b) noexcept {
    return !a.empty() && a.size() == b.size() && a.size() < kPathCapacity &&
        CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(),
                             static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}

inline Path Parent(Path path) noexcept {
    const auto slash = path.rfind(L'\\');
    return slash == Path::npos ? Path{} : path.substr(0, slash);
}

inline Path Leaf(Path path) noexcept {
    const auto slash = path.rfind(L'\\');
    return slash == Path::npos ? path : path.substr(slash + 1);
}

inline bool DrivePath(Path path) noexcept {
    if (path.size() < 4 || path.size() >= kPathCapacity || path.substr(1, 2) != L":\\" ||
        !((path[0] >= L'A' && path[0] <= L'Z') || (path[0] >= L'a' && path[0] <= L'z'))) return false;
    path.remove_prefix(3);
    for (;;) {
        const auto slash = path.find(L'\\');
        const auto part = path.substr(0, slash);
        if (part.empty() || part.back() == L'.' || part.back() == L' ' ||
            part.find_first_of(L"/:*?\"<>|") != Path::npos) return false;
        for (wchar_t c : part) if (c < 32) return false;
        if (slash == Path::npos) return true;
        path.remove_prefix(slash + 1);
    }
}

inline Family Identify(Path filename) noexcept {
    if (Same(filename, L"larp.exe")) return Family::Larp;
    if (Same(filename, L"vodka.exe")) return Family::Vodka;
    if (Same(filename, L"darner.exe")) return Family::Darner;
    if (Same(filename, L"victory.exe") || Same(filename, L"victory-nvidia.exe") ||
        Same(filename, L"victory-amd.exe")) return Family::Victory;
    return Family::None;
}

// The override means the extra mods directory for VODKA, or the home
// directory for Darner/VIctory. Never accept a generic "*\mods" match.
inline Placement Match(Path exe, Path dll, Path local = {}, Path overrideDir = {}) noexcept {
    if (!DrivePath(exe) || !DrivePath(dll) || !Same(Leaf(dll), L"ScriptHookVI.dll")) return {};
    const Family family = Identify(Leaf(exe));
    if (family == Family::None) return {};
    const Path bin = Parent(exe), mods = Parent(dll), root = Parent(mods);
    const bool overridden = !overrideDir.empty();
    if (overrideDir.ends_with(L'\\')) overrideDir.remove_suffix(1);
    if (local.ends_with(L'\\')) local.remove_suffix(1);
    if (family == Family::Vodka && DrivePath(overrideDir) && Same(mods, overrideDir))
        return {family, Location::Extra};
    if (!Same(Leaf(mods), L"mods")) return {};
    if (family == Family::Larp || family == Family::Vodka) {
        if (Same(root, bin)) return {family, Location::Adjacent};
        if (family == Family::Vodka) return {};
        if (Same(Leaf(bin), L"bin") && Same(root, Parent(bin))) return {family, Location::Parent};
    } else if (overridden) {
        if (DrivePath(overrideDir) && Same(root, overrideDir)) return {family, Location::Home};
        return {};
    }
    const Path folder = family == Family::Larp ? L"larp" : family == Family::Darner ? L"darner" : L"victory";
    if (DrivePath(local) && Same(Parent(root), local) && Same(Leaf(root), folder))
        return {family, Location::AppData};
    return {};
}

inline Path Env(const wchar_t* name, wchar_t (&buffer)[kPathCapacity]) noexcept {
    const DWORD n = GetEnvironmentVariableW(name, buffer, kPathCapacity);
    if (!n) return {};
    if (n >= kPathCapacity) return L"?"; // A truncated home must not select the default.
    for (DWORD i = 0; i < n; ++i) if (buffer[i] == L'/') buffer[i] = L'\\';
    return {buffer, n};
}

inline Placement Detect(HINSTANCE instance) noexcept {
    wchar_t exe[kPathCapacity], dll[kPathCapacity], local[kPathCapacity], custom[kPathCapacity];
    DWORD m = kPathCapacity;
    if (!QueryFullProcessImageNameW(GetCurrentProcess(), 0, exe, &m))
        m = GetModuleFileNameW(nullptr, exe, kPathCapacity);
    const DWORD n = GetModuleFileNameW(instance, dll, kPathCapacity);
    if (!m || !n || m >= kPathCapacity || n >= kPathCapacity) return {};
    const Path process{exe, m};
    Path extra;
    switch (Identify(Leaf(process))) {
    case Family::Vodka: extra = Env(L"LARP_MODS_DIR", custom); break;
    case Family::Darner: extra = Env(L"DARNER_HOME", custom); break;
    case Family::Victory: extra = Env(L"VICTORY_HOME", custom); break;
    case Family::Larp: break;
    default: return {};
    }
    return Match(process, {dll, n}, Env(L"LOCALAPPDATA", local), extra);
}
} // namespace shvi::runner
