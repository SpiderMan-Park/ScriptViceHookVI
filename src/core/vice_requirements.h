// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Independent host only. ViceHook 0.35.0 SDK main.h, "A plugin's manifest".
// Check the original ASI's sibling before loading it, including on a hot reload.
// This is a requirements check, never permission to execute a tool or load a DLL.
#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace shvi::vice_requirements {
namespace detail {
using W = std::wstring_view;
using S = std::string_view;
constexpr std::size_t maxBytes = 64u * 1024u;
constexpr std::size_t maxItems = 128;
constexpr std::size_t maxPath = 1000;
constexpr std::size_t maxValue = 2047;

inline bool equal(W a, W b) {
    return a.size() == b.size() && (a.empty() ||
        CompareStringOrdinal(a.data(), static_cast<int>(a.size()),
                             b.data(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL);
}
inline bool leaf(W name) {
    if (name.empty() || name.size() > 255 || name.front() == L'.' || name.front() == L' ' ||
        name.back() == L'.' || name.back() == L' ' || name.find_first_of(L"\\/:*?\"<>|") != W::npos)
        return false;
    for (wchar_t c : name) if (c < 32 || c == 127) return false;
    auto base = name.substr(0, name.find(L'.'));
    while (!base.empty() && base.back() == L' ') base.remove_suffix(1);
    for (const auto* device : {L"CON", L"PRN", L"AUX", L"NUL", L"CONIN$", L"CONOUT$"})
        if (equal(base, device)) return false;
    return !(base.size() == 4 && (equal(base.substr(0, 3), L"COM") || equal(base.substr(0, 3), L"LPT")) &&
             W(L"0123456789\u00b9\u00b2\u00b3").find(base.back()) != W::npos);
}

struct File {
    HANDLE h = INVALID_HANDLE_VALUE;
    explicit File(HANDLE handle) : h(handle) {}
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    File(File&& f) noexcept : h(std::exchange(f.h, INVALID_HANDLE_VALUE)) {}
    ~File() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
    bool info(bool directory, BY_HANDLE_FILE_INFORMATION& meta) const {
        return h != INVALID_HANDLE_VALUE && GetFileType(h) == FILE_TYPE_DISK &&
               GetFileInformationByHandle(h, &meta) &&
               !(meta.dwFileAttributes & (FILE_ATTRIBUTE_DEVICE | FILE_ATTRIBUTE_REPARSE_POINT |
                                           FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS |
                                           FILE_ATTRIBUTE_RECALL_ON_OPEN)) &&
               bool(meta.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == directory &&
               (directory || meta.nNumberOfLinks == 1);
    }
};

// Hold the components against replacement while inspecting the leaf. Never
// follow an alias, a linked file, a remote share or a device path.
struct Directory {
    std::wstring root;
    std::vector<File> held;
    bool pin(W dir) {
        if (dir.size() < 3 || dir.size() >= maxPath || dir[1] != L':' || dir[2] != L'\\' ||
            !((dir[0] >= L'A' && dir[0] <= L'Z') || (dir[0] >= L'a' && dir[0] <= L'z'))) return false;
        if (dir.size() > 3 && dir.back() == L'\\') dir.remove_suffix(1);
        root = dir.substr(0, 3);
        const auto drive = GetDriveTypeW(root.c_str());
        if (drive != DRIVE_FIXED && drive != DRIVE_REMOVABLE && drive != DRIVE_RAMDISK) return false;
        for (std::size_t i = 3; i < dir.size();) {
            const auto end = dir.find(L'\\', i);
            const auto part = dir.substr(i, end - i);
            // Dot-prefixed ordinary directories (including private test trees) are legal.
            if (part.empty() || part == L"." || part == L".." || part.back() == L' ' ||
                part.back() == L'.' || part.size() > 255 ||
                part.find_first_of(L"/:*?\"<>|") != W::npos ||
                std::any_of(part.begin(), part.end(), [](wchar_t c){return c < 32;})) return false;
            root += part;
            auto& f = held.emplace_back(CreateFileW(root.c_str(), FILE_READ_ATTRIBUTES,
                FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
            BY_HANDLE_FILE_INFORMATION m{};
            if (!f.info(true, m)) return false;
            root += L'\\';
            if (end == W::npos) break;
            i = end + 1;
        }
        return true;
    }
    enum class Result { missing, denied, found };
    Result read(W name, std::string* dest = nullptr, std::size_t limit = maxBytes) const {
        if (root.empty() || !leaf(name) || root.size() + name.size() >= maxPath) return Result::denied;
        const std::wstring path = root + std::wstring(name);
        File file(CreateFileW(path.c_str(), dest ? GENERIC_READ : FILE_READ_ATTRIBUTES, FILE_SHARE_READ,
                              nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        if (file.h == INVALID_HANDLE_VALUE)
            return GetLastError() == ERROR_FILE_NOT_FOUND ? Result::missing : Result::denied;
        BY_HANDLE_FILE_INFORMATION m{};
        if (!file.info(false, m)) return Result::denied;
        if (dest) {
            if (m.nFileSizeHigh || m.nFileSizeLow > limit) return Result::denied;
            dest->resize(m.nFileSizeLow);
            DWORD got{};
            if (m.nFileSizeLow && (!ReadFile(file.h, dest->data(), m.nFileSizeLow, &got, nullptr) ||
                                   got != m.nFileSizeLow)) return Result::denied;
        }
        return Result::found;
    }
};

inline W trim(W s) {
    auto a = s.find_first_not_of(L" \t");
    return a == W::npos ? W{} : s.substr(a, s.find_last_not_of(L" \t") + 1 - a);
}
inline std::string utf8(W s) {
    if (s.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()),
                                nullptr, 0, nullptr, nullptr);
    if (!n) return {};
    std::string text(static_cast<std::size_t>(n), '\0');
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()),
                             text.data(), n, nullptr, nullptr)) return {};
    return text;
}
inline bool decode(S raw, std::wstring& out) {
    if (raw.empty() || raw.size() > maxBytes) return false;
    if (raw.starts_with("\xff\xfe")) {
        raw.remove_prefix(2);
        if (raw.size() % 2 != 0 || raw.empty()) return false;
        out.resize(raw.size() / 2);
        std::memcpy(out.data(), raw.data(), raw.size());
        if (utf8(out).empty()) return false;
    } else {
        if (raw.starts_with("\xef\xbb\xbf")) raw.remove_prefix(3);
        out.resize(raw.size());
        int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, raw.data(), static_cast<int>(raw.size()),
                                    out.data(), static_cast<int>(out.size()));
        if (n < 1) return false;
        out.resize(static_cast<std::size_t>(n));
    }
    return std::none_of(out.begin(), out.end(), [](wchar_t c){
        return c == 127 || (c < 32 && c != L'\r' && c != L'\n' && c != L'\t');
    });
}

inline bool version(W s, std::uint32_t& encoded) {
    encoded = 0;
    for (unsigned i = 0; i < 3; ++i) {
        const auto dot = s.find(L'.');
        auto digits = s.substr(0, dot);
        if (digits.empty() || digits.size() > 3) return false;
        unsigned v = 0;
        for (wchar_t c : digits) {
            if (c < L'0' || c > L'9') return false;
            v = 10u * v + static_cast<unsigned>(c - L'0');
        }
        if (v > 255u) return false;
        encoded |= v << (16u - 8u * i);
        if (dot == W::npos) return i > 0;
        s.remove_prefix(dot + 1);
    }
    return false;
}
inline bool identifier(W s) {
    auto alpha = [](wchar_t c){return (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') || c == L'_';};
    return !s.empty() && s.size() <= 128 && alpha(s.front()) &&
           std::all_of(s.begin(), s.end(), [&](wchar_t c){return alpha(c) || (c >= L'0' && c <= L'9');});
}
struct Needs {
    std::uint32_t minimum = 0;
    std::vector<std::string> exports;
    std::vector<std::wstring> tools;
};

inline std::string parse(S bytes, Needs& needs) {
    std::wstring text;
    if (!decode(bytes, text)) return "invalid .manifest.ini encoding, size or control character";
    W rest(text);
    bool plugin = false, seenPlugin = false;
    unsigned seen = 0;
    while (!rest.empty()) {
        const auto eol = rest.find_first_of(L"\r\n");
        W line = trim(rest.substr(0, eol));
        rest = eol == W::npos ? W{} : rest.substr(eol + 1);
        if (line.empty() || line.front() == L';' || line.front() == L'#') continue;
        if (line.front() == L'[') {
            if (line.back() != L']' || line.size() < 3) return "invalid .manifest.ini section";
            const auto section = trim(line.substr(1, line.size() - 2));
            if (section.empty() || section.find_first_of(L"[]") != W::npos) return "invalid .manifest.ini section";
            plugin = equal(section, L"plugin");
            if (plugin && seenPlugin) return "duplicate [plugin] section";
            seenPlugin |= plugin;
            continue;
        }
        const auto eq = line.find(L'=');
        if (eq == W::npos || trim(line.substr(0, eq)).empty()) return "invalid .manifest.ini assignment";
        if (!plugin) continue;
        const auto key = trim(line.substr(0, eq));
        W value = trim(line.substr(eq + 1));
        if (value.size() > maxValue) return ".manifest.ini value exceeds 2047 characters";
        unsigned bit = equal(key, L"min_vicehook") ? 1u : equal(key, L"exports") ? 2u :
                       equal(key, L"tools") ? 4u : 0u;
        if (!bit) {
            // Official update metadata carries no load-time privilege.
            if (equal(key, L"version") || equal(key, L"github") || equal(key, L"asset")) continue;
            return "unknown key in [plugin]";
        }
        if (seen & bit) return "duplicate [plugin] requirement";
        seen |= bit;
        if (value.size() >= 2 && (value.front() == L'"' || value.front() == L'\'') &&
            value.front() == value.back()) value = trim(value.substr(1, value.size()-2));
        if (bit == 1u) {
            if (!version(value, needs.minimum)) return "invalid min_vicehook (expected M.m or M.m.p)";
            continue;
        }
        if (value.empty()) continue;
        for (;;) {
            const auto comma = value.find(L',');
            const W part = trim(value.substr(0, comma));
            if (needs.exports.size() + needs.tools.size() >= maxItems) return "too many requirements";
            if (bit == 2u) {
                if (!identifier(part)) return "invalid export name";
                needs.exports.push_back(utf8(part));
            } else {
                if (!leaf(part)) return "unsafe tool name (expected a file name only)";
                needs.tools.emplace_back(part);
            }
            if (comma == W::npos) break;
            value.remove_prefix(comma + 1);
        }
    }
    return seenPlugin ? std::string{} : "missing [plugin] in .manifest.ini";
}

// The first ASI may itself be the first importer of ViceHook.dll. Inspect the
// small /NOENTRY shim as file data in that case. Do not call LoadLibrary or
// resolve any code from a file supplied by a plugin.
struct Shim {
    std::string bytes;
    std::vector<IMAGE_SECTION_HEADER> sections;
    IMAGE_DATA_DIRECTORY table{};
    IMAGE_EXPORT_DIRECTORY exports{};
    template<class T> bool fileAt(std::size_t at, T& out) const {
        if (at > bytes.size() || sizeof(T) > bytes.size()-at) return false;
        std::memcpy(&out, bytes.data()+at, sizeof(T));
        return true;
    }
    S data(std::uint64_t rva) const {
        for (const auto& s : sections) {
            if (rva < s.VirtualAddress) continue;
            const auto off = rva - s.VirtualAddress;
            const auto n = (std::min)(s.Misc.VirtualSize, s.SizeOfRawData);
            if (off < n) return S(bytes).substr(s.PointerToRawData + off, n-off);
        }
        return {};
    }
    template<class T> bool read(DWORD rva, std::size_t index, T& out) const {
        const auto b = data(rva + index * sizeof(T));
        if (!rva || b.size() < sizeof(T)) return false;
        std::memcpy(&out, b.data(), sizeof(T));
        return true;
    }
    bool init() {
        IMAGE_DOS_HEADER dos{};
        IMAGE_NT_HEADERS64 nt{};
        if (!fileAt(0, dos) || dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew <= 0 ||
            !fileAt(static_cast<std::size_t>(dos.e_lfanew), nt)) return false;
        const auto& f = nt.FileHeader;
        const auto& opt = nt.OptionalHeader;
        if (nt.Signature != IMAGE_NT_SIGNATURE || f.Machine != IMAGE_FILE_MACHINE_AMD64 ||
            !(f.Characteristics & IMAGE_FILE_DLL) || !f.NumberOfSections || f.NumberOfSections > 96 ||
            f.SizeOfOptionalHeader != sizeof(opt) || opt.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
            opt.AddressOfEntryPoint || !opt.NumberOfRvaAndSizes) return false;
        table = opt.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
        if (!table.VirtualAddress || table.Size < sizeof(exports)) return false;
        sections.resize(f.NumberOfSections);
        std::size_t at = static_cast<std::size_t>(dos.e_lfanew) + sizeof(nt);
        for (auto& s : sections) {
            if (!fileAt(at, s) || s.PointerToRawData > bytes.size() ||
                s.SizeOfRawData > bytes.size() - s.PointerToRawData) return false;
            at += sizeof(s);
        }
        return table.Size <= data(table.VirtualAddress).size() &&
            read(table.VirtualAddress, 0, exports) && exports.NumberOfNames &&
            exports.NumberOfNames <= 4096 && exports.NumberOfFunctions <= 4096;
    }
    bool has(S name, S target) const {
        for (DWORD i = 0; i < exports.NumberOfNames; ++i) {
            DWORD symbol{};
            if (!read(exports.AddressOfNames, i, symbol)) return false;
            const auto symbolText = data(symbol);
            if (symbolText.size() <= name.size() || symbolText[name.size()] ||
                !symbolText.starts_with(name)) continue;
            WORD ordinal{};
            DWORD address{};
            if (!read(exports.AddressOfNameOrdinals, i, ordinal) || ordinal >= exports.NumberOfFunctions ||
                !read(exports.AddressOfFunctions, ordinal, address) || address < table.VirtualAddress ||
                address - table.VirtualAddress >= table.Size) return false;
            auto forward = data(address).substr(0, table.Size - (address - table.VirtualAddress));
            const auto end = forward.find('\0');
            return end != S::npos && forward.substr(0,end) == target;
        }
        return false;
    }
};

inline std::wstring environment(const wchar_t* key) {
    const DWORD need = GetEnvironmentVariableW(key, nullptr, 0);
    if (need < 2 || need > 32767) return {};
    std::wstring value(need, L'\0');
    const auto copied = GetEnvironmentVariableW(key, value.data(), need);
    if (!copied || copied >= need) return {};
    value.resize(copied);
    return value;
}
inline bool toolAt(W root, W name) {
    Directory dir;
    return dir.pin(root) && dir.read(name) == Directory::Result::found;
}
inline bool tool(const Directory& mods, W name) {
    if (mods.read(name) == Directory::Result::found) return true;
    // ViceHook.dll lives beside the ASIs in this mode. Check the two standard
    // local vicerpf locations without running the updater or probing versions.
    if (equal(name, L"vicerpf.exe")) {
        if (toolAt(mods.root + L"vicerpf", name)) return true;
        const auto app = environment(L"LOCALAPPDATA");
        if (!app.empty() && toolAt(app + L"\\ViceHook\\vicerpf", name)) return true;
    }
    const auto path = environment(L"PATH");
    W rest(path);
    for (std::size_t i=0; i<maxItems && !rest.empty(); ++i) {
        const auto sep = rest.find(L';');
        W part = trim(rest.substr(0, sep));
        if (part.size() >= 2 && part.front() == L'"' && part.back() == L'"')
            part = part.substr(1,part.size()-2);
        if (toolAt(part,name)) return true;
        if (sep == W::npos) break;
        rest.remove_prefix(sep+1);
    }
    return false;
}

template<class Export, class Tool>
inline std::string evaluate(const Needs& needs, Export exported, Tool installed) {
    std::string why;
    auto add = [&](std::string problem) {
        if (!why.empty()) why += ", ";
        why += problem;
    };
    // There is no claim of full compatibility with any released ViceHook.
    const auto v = needs.minimum;
    if (v) add("needs ViceHook " + std::to_string(v >> 16) + "." + std::to_string((v >> 8) & 255u) +
               "." + std::to_string(v & 255u) + " (independent compatibility version 0.0.0)");
    for (const auto& name : needs.exports)
        if (!exported(name)) add("missing export " + name);
    for (const auto& name : needs.tools)
        if (!installed(name)) add("missing local tool " + utf8(name));
    return why;
}
} // namespace detail

// 'forwarder' is an optional, already validated, live handle to our own
// ViceHook.dll. When it isn't loaded, require the exact on-disk redirect and
// a real target in this ScriptHookVI module. A missing INI imposes no gate.
inline std::string check(std::wstring_view dir, std::wstring_view file, HMODULE forwarder = nullptr) try {
    using namespace detail;
    if (!leaf(file) || file.size() <= 4 || !equal(file.substr(file.size()-4), L".asi"))
        return "invalid ASI name for .manifest.ini";
    Directory mods;
    if (!mods.pin(dir)) return "unsafe plugin directory for .manifest.ini";
    std::string ini;
    const std::wstring sibling = std::wstring(file.substr(0,file.size()-4)) + L".manifest.ini";
    const auto read = mods.read(sibling, &ini);
    if (read == Directory::Result::missing) return {};
    if (read != Directory::Result::found) return "unsafe, unreadable or oversized .manifest.ini (64 KiB maximum)";
    Needs needs;
    if (auto why = parse(ini, needs); !why.empty()) return why;
    Shim shim;
    HMODULE self = nullptr;
    std::string issue;
    if (!needs.exports.empty()) {
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&check), &self)) issue = "cannot verify export targets";
        else if (!forwarder && (mods.read(L"ViceHook.dll", &shim.bytes, 4u * 1024u * 1024u) != Directory::Result::found ||
                                 !shim.init())) issue = "missing or invalid independent ViceHook.dll beside the ASI";
    }
    auto available = [&](const std::string& symbol) {
        struct Entry { const char* name; const char* target; };
        static constexpr Entry entries[]{
#define SHVI_VH_ENTRY(label, target) {#label, #target},
#include "vice_exports.inc"
#undef SHVI_VH_ENTRY
        };
        if (!issue.empty()) return false;
        for (const auto& item : entries) if (symbol == item.name) {
            const auto target = GetProcAddress(self, item.target);
            if (!target) return false;
            if (forwarder) return GetProcAddress(forwarder, item.name) == target;
            return shim.has(item.name, std::string("ScriptHookVI.") + item.target);
        }
        return false;
    };
    auto why = evaluate(needs, available, [&](W name){return tool(mods, name);});
    if (!issue.empty()) why += " (" + issue + ")";
    return why;
} catch (...) { return "cannot verify .manifest.ini requirements"; }
} // namespace shvi::vice_requirements
