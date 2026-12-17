#include "resource_service.h"

#include "json.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <shared_mutex>
#include <string_view>
#include <utility>
#include <vector>

namespace shvi::resources {
namespace {

constexpr std::size_t kMaxPacks = 2048;
constexpr std::size_t kMaxFiles = 32768;
constexpr std::size_t kMaxPackFiles = 256;
constexpr std::size_t kMaxDependencies = 64;
constexpr std::size_t kMaxManifest = 64 * 1024;
constexpr std::size_t kManifestBudget = 16 * 1024 * 1024;
constexpr std::size_t kMaxPath = 1024;
constexpr std::size_t kMaxDepth = 16;

using Summary = shvi_resources_summary_v1;
using Info = shvi_resource_info_v1;
using PackInfo = shvi_pack_info_v1;
using Value = json::Value;
using Kind = Value::Kind;

template <std::size_t N>
void CopyText(char (&destination)[N], std::string_view value) {
    auto n = (std::min)(N - 1, value.size());
    while (n && n < value.size() && (static_cast<unsigned char>(value[n]) & 0xc0) == 0x80) --n;
    if (n) std::memcpy(destination, value.data(), n);
    destination[n] = 0;
}

std::wstring Wide(std::string_view s) {
    if (s.empty()) return {};
    const auto len = static_cast<int>(s.size());
    const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), len, nullptr, 0);
    if (!n) return {};
    std::wstring result(n, 0);
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), len, result.data(), n)) return {};
    return result;
}

std::string Utf8(std::wstring_view s) {
    const auto len = static_cast<int>(s.size());
    const int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s.data(), len, nullptr, 0, nullptr, nullptr);
    if (!n) return {};
    std::string result(n, 0);
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s.data(), len, result.data(), n, nullptr, nullptr)) return {};
    return result;
}

bool Digit(char c) { return c >= '0' && c <= '9'; }
bool Name(std::string_view name) {
    auto alnum = [](char c) { return (c >= 'a' && c <= 'z') || Digit(c); };
    if (name.empty() || !alnum(name.front()) || name.back() == '.') return false;
    return std::all_of(name.begin(), name.end(), [=](char c) {
        return alnum(c) || c == '-' || c == '_' || c == '.';
    });
}
bool PackId(std::string_view s) { return s.size() < SHVI_PACK_ID_CAPACITY && Name(s); }

bool Key(std::string_view s) {
    if (s.size() >= SHVI_RESOURCE_KEY_CAPACITY) return false;
    for (;;) {
        auto slash = s.find('/');
        if (!Name(s.substr(0, slash))) return false;
        if (slash == s.npos) return true;
        s.remove_prefix(slash + 1);
    }
}

bool NumericPart(std::string_view s) {
    return !s.empty() && (s.size() == 1 || s.front() != '0') && std::all_of(s.begin(), s.end(), Digit);
}

bool Version(std::string_view version) {
    if (version.size() >= SHVI_PACK_VERSION_CAPACITY) return false;
    for (int part = 0; part < 2; ++part) {
        auto dot = version.find('.');
        if (dot == version.npos || !NumericPart(version.substr(0, dot))) return false;
        version.remove_prefix(dot + 1);
    }
    return NumericPart(version);
}

template <typename T>
bool Integer(const Value* v, T& result) {
    if (!v || v->kind != Kind::Number) return false;
    std::string_view number = v->str;
    if (!number.empty() && number.front() == '-') number.remove_prefix(1);
    if (!NumericPart(number)) return false;
    auto end = v->str.data() + v->str.size();
    auto parsed = std::from_chars(v->str.data(), end, result);
    return parsed.ec == std::errc{} && parsed.ptr == end;
}

// Check each component before joining it to the trusted directory. Device
// names remain reserved even with an extension. ':' would permit an NTFS stream.
bool Component(std::wstring_view name) {
    if (name.empty() || name.size() > 255 || name.front() == L' ' || name.back() == L' ' || name.back() == L'.')
        return false;
    if (name.find_first_of(L"/\\:*?\"<>|") != name.npos ||
        std::any_of(name.begin(), name.end(), [](wchar_t c) { return c < 32; })) return false;
    auto base = name.substr(0, name.find('.'));
    while (!base.empty() && base.back() == ' ') base.remove_suffix(1);
    auto same = [base](const wchar_t* s) {
        return CompareStringOrdinal(base.data(), static_cast<int>(base.size()), s, -1, TRUE) == CSTR_EQUAL;
    };
    if (same(L"CON") || same(L"PRN") || same(L"AUX") || same(L"NUL") || same(L"CONIN$") || same(L"CONOUT$"))
        return false;
    if (base.size() == 4 && std::wstring_view(L"0123456789\u00b9\u00b2\u00b3").find(base[3]) != base.npos &&
        (CompareStringOrdinal(base.data(), 3, L"COM", 3, TRUE) == CSTR_EQUAL ||
         CompareStringOrdinal(base.data(), 3, L"LPT", 3, TRUE) == CSTR_EQUAL)) return false;
    return true;
}

bool DataPath(std::wstring_view path) {
    if (path.empty() || path.size() > kMaxPath) return false;
    for (std::size_t depth = 0; depth < kMaxDepth; ++depth) {
        auto slash = path.find('/');
        if (!Component(path.substr(0, slash))) return false;
        if (slash == path.npos) {
            // The service never executes a file. Also reject common code payloads
            // at the manifest boundary so an ASI directory is not a data pack.
            const auto dot = path.rfind('.');
            if (dot == path.npos) return true;
            const auto ext = path.substr(dot);
            for (const auto* code : {L".asi", L".dll", L".exe", L".com", L".sys", L".scr", L".msi", L".lnk",
                                     L".ps1", L".bat", L".cmd", L".py", L".lua", L".js", L".vbs", L".url"})
                if (CompareStringOrdinal(ext.data(), static_cast<int>(ext.size()), code, -1, TRUE) == CSTR_EQUAL)
                    return false;
            return true;
        }
        path.remove_prefix(slash + 1);
    }
    return false;
}

struct Handle {
    HANDLE value = INVALID_HANDLE_VALUE;
    Handle() = default;
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    Handle(Handle&& other) noexcept : value(std::exchange(other.value, INVALID_HANDLE_VALUE)) {}
    ~Handle() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); }
};

struct FileIdentity {
    uint64_t size, index, written, created;
    DWORD volume;
    bool operator==(const FileIdentity&) const = default;
};

uint64_t Pair(DWORD hi, DWORD lo) { return (static_cast<uint64_t>(hi) << 32) | lo; }

int Inspect(HANDLE handle, bool directory, FileIdentity* stamp) {
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(handle, &info)) return SHVI_RESOURCE_E_IO;
    constexpr DWORD forbidden = FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE | FILE_ATTRIBUTE_OFFLINE;
    if ((info.dwFileAttributes & forbidden) || GetFileType(handle) != FILE_TYPE_DISK ||
        !!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != directory ||
        (!directory && info.nNumberOfLinks != 1)) return SHVI_RESOURCE_E_UNSAFE;
    if (stamp) {
        *stamp = {Pair(info.nFileSizeHigh, info.nFileSizeLow), Pair(info.nFileIndexHigh, info.nFileIndexLow),
                  Pair(info.ftLastWriteTime.dwHighDateTime, info.ftLastWriteTime.dwLowDateTime),
                  Pair(info.ftCreationTime.dwHighDateTime, info.ftCreationTime.dwLowDateTime), info.dwVolumeSerialNumber};
    }
    return SHVI_OK;
}

// Never validate a path and then reopen it for reading. Hold every ancestor
// without delete sharing, inspect each component without following a reparse
// point, and compare the OS-normalized name of the actual handle before use.
int Open(const std::wstring& path, bool directory, Handle& handle, FileIdentity* stamp = nullptr) {
    if (path.size() >= 32767) return SHVI_RESOURCE_E_UNSAFE;
    const DWORD flags = FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_NO_RECALL;
    handle.value = CreateFileW(path.c_str(), directory ? FILE_READ_ATTRIBUTES : GENERIC_READ,
                               FILE_SHARE_READ, nullptr, OPEN_EXISTING, flags, nullptr);
    if (handle.value == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) return SHVI_RESOURCE_E_NOT_FOUND;
        return SHVI_RESOURCE_E_IO;
    }
    if (int error = Inspect(handle.value, directory, stamp)) return error;
    std::wstring actual(path.size() + 1, L'\0');
    DWORD n = GetFinalPathNameByHandleW(handle.value, actual.data(), static_cast<DWORD>(actual.size()),
                                        FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (!n || n != path.size() ||
        CompareStringOrdinal(actual.data(), static_cast<int>(n), path.data(), static_cast<int>(n), TRUE) != CSTR_EQUAL)
        return SHVI_RESOURCE_E_UNSAFE;
    return SHVI_OK;
}

struct Directory {
    std::wstring path;
    std::vector<Handle> held;

    int Descend(std::wstring_view name) {
        if (!Component(name)) return SHVI_RESOURCE_E_UNSAFE;
        if (path.back() != L'\\') path += L'\\';
        path += name;
        held.emplace_back();
        return Open(path, true, held.back());
    }

    int Packs(std::wstring_view root) {
        // Only ordinary, absolute, local DOS drive paths are accepted.
        if (root.size() < 3 || root.size() > 30000 ||
            !((root.front() >= L'A' && root.front() <= L'Z') || (root.front() >= L'a' && root.front() <= L'z')) ||
            root[1] != L':' || (root[2] != L'\\' && root[2] != L'/')) return SHVI_RESOURCE_E_UNSAFE;
        // Reject malformed tails even if a preceding directory does not exist.
        auto remaining = root.substr(3);
        while (!remaining.empty()) {
            const auto separator = remaining.find_first_of(L"\\/");
            if (!Component(remaining.substr(0, separator))) return SHVI_RESOURCE_E_UNSAFE;
            if (separator == remaining.npos) break;
            remaining.remove_prefix(separator + 1);
        }
        std::wstring drive{root.front(), L':', L'\\'};
        UINT type = GetDriveTypeW(drive.c_str());
        if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE && type != DRIVE_RAMDISK) return SHVI_RESOURCE_E_UNSAFE;
        path = L"\\\\?\\" + drive;
        held.emplace_back();
        if (int error = Open(path, true, held.back())) return error;
        root.remove_prefix(3);
        while (!root.empty()) {
            auto slash = root.find_first_of(L"\\/");
            if (int error = Descend(root.substr(0, slash))) return error;
            if (slash == root.npos) break;
            root.remove_prefix(slash + 1);
        }
        return Descend(L"packs");
    }
};

int OpenFile(const Directory& base, std::wstring_view relative, Handle& handle, FileIdentity& stamp) {
    Directory child{base.path, {}};
    for (;;) {
        const auto slash = relative.find('/');
        if (slash == relative.npos) break;
        if (int error = child.Descend(relative.substr(0, slash))) return error;
        relative.remove_prefix(slash + 1);
    }
    if (!Component(relative)) return SHVI_RESOURCE_E_UNSAFE;
    child.path += L'\\';
    child.path += relative;
    return Open(child.path, false, handle, &stamp);
}

struct File {
    Info info{};
    std::wstring relative;
    FileIdentity stamp{};
    std::size_t owner = 0;
};
struct Dependency {
    std::string id, version;
};
struct Pack {
    PackInfo info{};
    std::vector<Dependency> dependencies;
    std::vector<File> files;

    void Reject(uint32_t state, std::string_view message) {
        info.state = state;
        CopyText(info.detail, message);
    }
    void Error(int error, std::string_view name) {
        if (error == SHVI_RESOURCE_E_UNSAFE) Reject(SHVI_PACK_UNSAFE, "Unsafe path or link: " + std::string(name));
        else if (error == SHVI_RESOURCE_E_LIMIT) Reject(SHVI_PACK_LIMIT, "Limit exceeded: " + std::string(name));
        else Reject(SHVI_PACK_UNAVAILABLE, "Missing or unreadable: " + std::string(name));
    }
};
struct Catalog {
    std::wstring root;
    Summary summary{};
    std::vector<Pack> packs;
    std::vector<File> files;
    std::map<std::string, std::size_t, std::less<>> byId;
    std::size_t manifestBytes = 0;
    std::size_t offered = 0;
};

// The shared JSON reader deliberately accepts a few conveniences in native
// tables. A manifest uses strict UTF-8 strings and decimal integer fields.
bool StringSyntax(std::string_view text) {
    if (text.empty() || Wide(text).empty()) return false;
    bool quoted = false;
    for (std::size_t i = 0; i < text.size(); ++i) {
        char c = text[i];
        if (c == '"') { quoted = !quoted; continue; }
        if (!quoted) continue;
        if (static_cast<unsigned char>(c) < 32) return false;
        if (c != '\\') continue;
        if (++i == text.size()) return false;
        if (text[i] == 'u') {
            for (int digit = 0; digit < 4; ++digit) {
                if (++i == text.size()) return false;
                char ch = text[i];
                if (!Digit(ch) && !(ch >= 'a' && ch <= 'f') && !(ch >= 'A' && ch <= 'F')) return false;
            }
        }
    }
    return !quoted;
}

void LoadManifest(Catalog& catalog, Pack& pack, std::size_t owner, const Directory& base) {
    Handle manifest;
    FileIdentity stamp{};
    if (int rc = OpenFile(base, L"pack.json", manifest, stamp)) return pack.Error(rc, "pack.json");
    if (stamp.size > kMaxManifest || stamp.size > kManifestBudget - catalog.manifestBytes)
        return pack.Error(SHVI_RESOURCE_E_LIMIT, "manifest bytes");
    catalog.manifestBytes += static_cast<std::size_t>(stamp.size);
    std::string text(static_cast<std::size_t>(stamp.size), 0);
    DWORD got = 0;
    if (!ReadFile(manifest.value, text.data(), static_cast<DWORD>(text.size()), &got, nullptr) || got != text.size())
        return pack.Error(SHVI_RESOURCE_E_IO, "pack.json");
    std::string_view view = text;
    if (view.starts_with("\xef\xbb\xbf")) view.remove_prefix(3);
    if (!StringSyntax(view)) return pack.Reject(SHVI_PACK_INVALID, "Invalid manifest encoding or string");
    auto object = json::Parse(view);
    if (!object || !object->IsObject()) return pack.Reject(SHVI_PACK_INVALID, "Expected a JSON object");
    constexpr std::array<std::string_view, 8> known{
        "format", "id", "version", "enabled", "priority", "game_build", "requires", "files"
    };
    std::set<std::string_view> seen;
    for (const auto& member : object->members) {
        const auto& key = member.first;
        if (std::find(known.begin(), known.end(), key) == known.end() || !seen.insert(key).second)
            return pack.Reject(SHVI_PACK_INVALID, "Unknown or duplicate manifest field");
    }
    uint32_t format = 0;
    if (!Integer(object->Get("format"), format) || format != 1)
        return pack.Reject(SHVI_PACK_INVALID, "Expected format 1");
    const auto* id = object->Get("id");
    if (!id || !id->IsString() || id->str != pack.info.id)
        return pack.Reject(SHVI_PACK_INVALID, "Pack ID must equal its folder name");
    const auto* version = object->Get("version");
    if (!version || !version->IsString() || !Version(version->str))
        return pack.Reject(SHVI_PACK_INVALID, "Expected version MAJOR.MINOR.PATCH");
    CopyText(pack.info.version, version->str);
    auto* enabled = object->Get("enabled");
    if (enabled && enabled->kind != Kind::Bool)
        return pack.Reject(SHVI_PACK_INVALID, "Expected a boolean enabled field");
    if (const auto* p = object->Get("priority"); p && !Integer(p, pack.info.priority))
        return pack.Reject(SHVI_PACK_INVALID, "Expected a signed 32-bit integer priority");
    if (const auto* b = object->Get("game_build"); b && (!Integer(b, pack.info.game_build) || !pack.info.game_build))
        return pack.Reject(SHVI_PACK_INVALID, "Expected a positive integer game_build");
    if (const auto* deps = object->Get("requires")) {
        if (!deps->IsObject()) return pack.Reject(SHVI_PACK_INVALID, "Expected a requires object");
        if (deps->members.size() > kMaxDependencies) return pack.Error(SHVI_RESOURCE_E_LIMIT, "dependency count");
        seen.clear();
        for (const auto& [name, requested] : deps->members) {
            if (!PackId(name) || !seen.insert(name).second || !requested.IsString() ||
                (requested.str != "*" && !Version(requested.str)))
                return pack.Reject(SHVI_PACK_INVALID, "Invalid or duplicate dependency");
            pack.dependencies.push_back({name, requested.str});
        }
        std::sort(pack.dependencies.begin(), pack.dependencies.end(),
                  [](const Dependency& a, const Dependency& b) { return a.id < b.id; });
        pack.info.dependency_count = static_cast<uint32_t>(pack.dependencies.size());
    }
    const auto* files = object->Get("files");
    if (!files || !files->IsObject()) return pack.Reject(SHVI_PACK_INVALID, "Expected a files object");
    if (files->members.size() > kMaxPackFiles) return pack.Error(SHVI_RESOURCE_E_LIMIT, "pack file count");
    pack.info.file_count = static_cast<uint32_t>(files->members.size());
    if (enabled && !enabled->b) return pack.Reject(SHVI_PACK_DISABLED, "Disabled by manifest");
    if (pack.info.game_build && pack.info.game_build != catalog.summary.game_build)
        return pack.Reject(SHVI_PACK_WRONG_BUILD, "Game build mismatch");
    if (files->members.size() > kMaxFiles - catalog.offered)
        return pack.Error(SHVI_RESOURCE_E_LIMIT, "catalog file budget");
    catalog.offered += files->members.size();
    seen.clear();
    for (const auto& [key, location] : files->members) {
        if (!Key(key) || !seen.insert(key).second || !location.IsString())
            return pack.Reject(SHVI_PACK_INVALID, "Invalid or duplicate resource key or non-string path");
        std::wstring relative = Wide(location.str);
        if (!DataPath(relative)) return pack.Error(SHVI_RESOURCE_E_UNSAFE, key);
        File file;
        Handle data;
        if (int rc = OpenFile(base, relative, data, file.stamp)) return pack.Error(rc, key);
        file.relative = Wide(pack.info.id) + L"/" + relative;
        file.owner = owner;
        file.info.generation = catalog.summary.generation;
        file.info.bytes = file.stamp.size;
        file.info.priority = pack.info.priority;
        CopyText(file.info.pack_id, pack.info.id);
        CopyText(file.info.key, key);
        pack.files.push_back(std::move(file));
    }
}

// An explicit DFS stack also handles a chain as deep as the pack limit.
// Only the cycle itself gets the cycle flag. Parents get a dependency error.
void Resolve(Catalog& catalog) {
    struct Frame { std::size_t index, next; };
    auto& packs = catalog.packs;
    std::vector<Frame> stack;
    std::vector<bool> visiting(packs.size());
    auto enter = [&](std::size_t index) {
        visiting[index] = true;
        stack.push_back({index, 0});
    };
    for (std::size_t i = 0; i < packs.size(); ++i) {
        if (packs[i].info.state) continue;
        enter(i);
        while (!stack.empty()) {
            auto& frame = stack.back();
            auto& pack = packs[frame.index];
            if (pack.info.state || frame.next == pack.dependencies.size()) {
                if (!pack.info.state) pack.info.state = SHVI_PACK_ACTIVE;
                visiting[frame.index] = false;
                stack.pop_back();
                continue;
            }
            const auto& dep = pack.dependencies[frame.next];
            auto found = catalog.byId.find(dep.id);
            if (found == catalog.byId.end()) {
                pack.Reject(SHVI_PACK_DEPENDENCY, "Missing dependency: " + dep.id);
                continue;
            }
            const auto target = found->second;
            auto& other = packs[target];
            if (visiting[target]) {
                for (auto it = stack.rbegin(); it != stack.rend(); ++it) {
                    packs[it->index].Reject(SHVI_PACK_CYCLE, "Dependency cycle involving " + dep.id);
                    if (it->index == target) break;
                }
            } else if (!other.info.state) {
                enter(target);
            } else if (other.info.state != SHVI_PACK_ACTIVE) {
                pack.Reject(SHVI_PACK_DEPENDENCY, "Inactive dependency: " + dep.id);
            } else if (dep.version != "*" && dep.version != other.info.version) {
                pack.Reject(SHVI_PACK_DEPENDENCY, "Version mismatch: " + dep.id + " needs " + dep.version);
            } else {
                ++frame.next;
            }
        }
    }
}

void Index(Catalog& catalog) {
    auto& summary = catalog.summary;
    auto& files = catalog.files;
    summary.pack_count = static_cast<uint32_t>(catalog.packs.size());
    files.reserve(catalog.offered);
    for (auto& pack : catalog.packs) {
        if (pack.info.state == SHVI_PACK_ACTIVE) {
            ++summary.active_count;
            for (auto& file : pack.files) files.push_back(std::move(file));
        } else if (pack.info.state == SHVI_PACK_DISABLED) {
            ++summary.disabled_count;
        } else {
            ++summary.rejected_count;
        }
        std::vector<File>().swap(pack.files);
        std::vector<Dependency>().swap(pack.dependencies);
    }
    catalog.byId.clear();
    std::sort(files.begin(), files.end(), [](const File& a, const File& b) {
        if (int k = std::strcmp(a.info.key, b.info.key)) return k < 0;
        if (a.info.priority != b.info.priority) return a.info.priority > b.info.priority;
        return std::strcmp(a.info.pack_id, b.info.pack_id) < 0;
    });
    summary.entry_count = static_cast<uint32_t>(files.size());
    for (std::size_t i = 0; i < files.size();) {
        std::size_t end = i + 1;
        while (end < files.size() && std::strcmp(files[i].info.key, files[end].info.key) == 0) ++end;
        files[i].info.selected = 1;
        ++catalog.packs[files[i].owner].info.selected_count;
        ++summary.resource_count;
        if (end - i > 1) ++summary.conflict_count;
        const auto count = static_cast<uint32_t>(end - i);
        for (; i < end; ++i) files[i].info.providers = count;
    }
}

struct Search {
    HANDLE handle;
    ~Search() { if (handle != INVALID_HANDLE_VALUE) FindClose(handle); }
};

int Scan(Catalog& catalog) {
    Directory base;
    const int root = base.Packs(catalog.root);
    if (root == SHVI_RESOURCE_E_NOT_FOUND) {
        CopyText(catalog.summary.detail, "No packs directory");
        return SHVI_OK;
    }
    if (root) {
        CopyText(catalog.summary.detail, "Unsafe or inaccessible packs root");
        return root;
    }
    std::vector<std::wstring> names;
    WIN32_FIND_DATAW item{};
    Search search{FindFirstFileW((base.path + L"\\*").c_str(), &item)};
    if (search.handle == INVALID_HANDLE_VALUE) {
        if (GetLastError() == ERROR_FILE_NOT_FOUND) return SHVI_OK;
        CopyText(catalog.summary.detail, "Could not enumerate packs");
        return SHVI_RESOURCE_E_IO;
    }
    do {
        std::wstring_view name = item.cFileName;
        if (!(item.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || name == L"." || name == L"..") continue;
        if (names.size() == kMaxPacks) {
            CopyText(catalog.summary.detail, "Pack directory limit exceeded");
            return SHVI_RESOURCE_E_LIMIT;
        }
        names.emplace_back(name);
    } while (FindNextFileW(search.handle, &item));
    if (GetLastError() != ERROR_NO_MORE_FILES) {
        CopyText(catalog.summary.detail, "Incomplete pack enumeration");
        return SHVI_RESOURCE_E_IO;
    }
    std::sort(names.begin(), names.end());
    catalog.packs.reserve(names.size());
    for (const auto& name : names) {
        const auto index = catalog.packs.size();
        auto& pack = catalog.packs.emplace_back();
        pack.info.generation = catalog.summary.generation;
        const auto id = Utf8(name);
        CopyText(pack.info.folder, id);
        if (!PackId(id) || !Component(name)) {
            pack.Reject(SHVI_PACK_INVALID, "Invalid pack directory name");
            continue;
        }
        CopyText(pack.info.id, id);
        auto [it, inserted] = catalog.byId.emplace(id, index);
        if (!inserted) {
            catalog.packs[it->second].Reject(SHVI_PACK_INVALID, "Duplicate directory ID");
            pack.Reject(SHVI_PACK_INVALID, "Duplicate directory ID");
            continue;
        }
        Directory dir{base.path, {}};
        if (int rc = dir.Descend(name)) {
            pack.Error(rc, id);
            continue;
        }
        LoadManifest(catalog, pack, index, dir);
    }
    Resolve(catalog);
    Index(catalog);
    return SHVI_OK;
}

std::mutex lifecycle;
// Queue readers behind a pending publication instead of continually admitting
// new disk reads while the host waits to stop.
std::mutex entrance;
std::shared_mutex access;
std::unique_ptr<Catalog> current;
uint64_t generation = 0;

template <typename F>
int WithCatalog(F fn) noexcept {
    try {
        std::unique_lock entering(entrance);
        std::shared_lock lock(access);
        entering.unlock();
        if (!current) return SHVI_E_NOT_READY;
        return fn(static_cast<const Catalog&>(*current));
    } catch (...) {
        return SHVI_E_FAILED;
    }
}

int SummaryOf(Summary* out) noexcept {
    if (!out) return SHVI_E_INVALID_ARG;
    *out = {};
    return WithCatalog([&](const Catalog& c) {
        *out = c.summary;
        return SHVI_OK;
    });
}

int PackAt(uint32_t index, PackInfo* out) noexcept {
    if (!out) return SHVI_E_INVALID_ARG;
    *out = {};
    return WithCatalog([&](const Catalog& c) {
        if (index >= c.packs.size()) return SHVI_RESOURCE_E_NOT_FOUND;
        *out = c.packs[index].info;
        return SHVI_OK;
    });
}

int EntryAt(uint32_t index, Info* out) noexcept {
    if (!out) return SHVI_E_INVALID_ARG;
    *out = {};
    return WithCatalog([&](const Catalog& c) {
        if (index >= c.files.size()) return SHVI_RESOURCE_E_NOT_FOUND;
        *out = c.files[index].info;
        return SHVI_OK;
    });
}

bool InputKey(const char* key, std::string_view& out) {
    if (!key) return false;
    const std::size_t n = strnlen_s(key, SHVI_RESOURCE_KEY_CAPACITY);
    out = std::string_view(key, n);
    return Key(out);
}

const File* Lookup(const Catalog& c, std::string_view key) {
    auto it = std::lower_bound(c.files.begin(), c.files.end(), key,
                               [](const File& f, std::string_view k) { return std::string_view(f.info.key) < k; });
    return it != c.files.end() && it->info.key == key ? &*it : nullptr;
}

int Find(const char* key, Info* out) noexcept {
    if (!out) return SHVI_E_INVALID_ARG;
    Info copy{};
    std::string_view name;
    const auto rc = InputKey(key, name) ? WithCatalog([&](const Catalog& c) {
        const File* f = Lookup(c, name);
        if (!f) return SHVI_RESOURCE_E_NOT_FOUND;
        copy = f->info;
        return SHVI_OK;
    }) : SHVI_E_INVALID_ARG;
    *out = copy;
    return rc;
}

int Read(const char* key, uint64_t expected, uint64_t offset, void* destination,
         uint32_t capacity, uint32_t* written) noexcept {
    if (!written) return SHVI_E_INVALID_ARG;
    *written = 0;
    std::string_view name;
    if (!InputKey(key, name) || (capacity && !destination)) return SHVI_E_INVALID_ARG;
    if (capacity > SHVI_RESOURCE_MAX_READ) return SHVI_RESOURCE_E_LIMIT;
    return WithCatalog([&](const Catalog& c) {
        if (expected != c.summary.generation) return SHVI_RESOURCE_E_STALE;
        const File* f = Lookup(c, name);
        if (!f) return SHVI_RESOURCE_E_NOT_FOUND;
        if (offset > f->stamp.size) return SHVI_E_INVALID_ARG;
        Directory base;
        if (int error = base.Packs(c.root))
            return error == SHVI_RESOURCE_E_NOT_FOUND ? SHVI_RESOURCE_E_STALE : error;
        Handle data;
        FileIdentity now{};
        if (int error = OpenFile(base, f->relative, data, now))
            return error == SHVI_RESOURCE_E_NOT_FOUND ? SHVI_RESOURCE_E_STALE : error;
        if (now != f->stamp) return SHVI_RESOURCE_E_STALE;
        const auto n = static_cast<DWORD>((std::min)(uint64_t{capacity}, now.size - offset));
        if (!n) return SHVI_OK;
        LARGE_INTEGER position{};
        position.QuadPart = static_cast<LONGLONG>(offset);
        if (!SetFilePointerEx(data.value, position, nullptr, FILE_BEGIN)) return SHVI_RESOURCE_E_IO;
        // Publish bytes only after a complete read and a second metadata check.
        std::vector<unsigned char> buffer(n);
        DWORD got = 0;
        if (!ReadFile(data.value, buffer.data(), n, &got, nullptr) || got != n) return SHVI_RESOURCE_E_IO;
        if (int error = Inspect(data.value, false, &now)) return error;
        if (now != f->stamp) return SHVI_RESOURCE_E_STALE;
        std::memcpy(destination, buffer.data(), n);
        *written = n;
        return SHVI_OK;
    });
}

constexpr shvi_resources_v1 table{sizeof(shvi_resources_v1), SHVI_RESOURCES_ABI_MAJOR, SHVI_RESOURCES_ABI_MINOR,
                                  SummaryOf, PackAt, EntryAt, Find, Read};
} // namespace

int Start(const std::wstring& shviDir, std::uint32_t gameBuild) noexcept {
    try {
        std::lock_guard lifecycleLock(lifecycle);
        auto next = std::make_unique<Catalog>();
        next->root = shviDir;
        next->summary.generation = ++generation;
        next->summary.game_build = gameBuild;
        const int rc = Scan(*next);
        next->summary.scan_status = rc;
        std::lock_guard entering(entrance);
        std::unique_lock publish(access);
        current.swap(next);
        return rc;
    } catch (...) {
        Stop();
        return SHVI_E_FAILED;
    }
}

void Stop() noexcept {
    std::lock_guard lifecycleLock(lifecycle);
    std::lock_guard entering(entrance);
    std::unique_lock publish(access);
    current.reset();
}

const shvi_resources_v1* Api() noexcept { return &table; }

} // namespace shvi::resources
