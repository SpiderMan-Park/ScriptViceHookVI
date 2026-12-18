#include "plugin_plan.h"
#include "json.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <map>
#include <set>
#include <string_view>
#include <utility>

namespace shvi::plugins {
namespace {

using Value = json::Value;
using Version = std::array<std::uint32_t, 3>;
constexpr std::wstring_view kSuffix = L".shvi.json";
constexpr DWORD kMaxBytes = 64 * 1024;
constexpr std::size_t kMaxItems = 128;
constexpr DWORD kUnsafeFile = FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE;

struct Handle {
    HANDLE value;
    explicit Handle(HANDLE h) : value(h) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); }
};

int Compare(std::wstring_view a, std::wstring_view b) {
    // File names are compared independently of the process locale.
    if (a.empty() || b.empty()) return a.empty() == b.empty() ? 0 : a.empty() ? -1 : 1;
    const int order = CompareStringOrdinal(a.data(), static_cast<int>(a.size()),
                                           b.data(), static_cast<int>(b.size()), TRUE);
    return order ? order - CSTR_EQUAL : a.compare(b);
}

struct FileLess {
    bool operator()(const std::wstring& a, const std::wstring& b) const { return Compare(a, b) < 0; }
};

bool EndsWith(std::wstring_view name, std::wstring_view suffix) {
    return name.size() >= suffix.size() && Compare(name.substr(name.size() - suffix.size()), suffix) == 0;
}

bool SafeName(std::wstring_view name) {
    if (name.size() <= 4 || name.size() > 255 || name.front() == L'.' || !EndsWith(name, L".asi")) return false;
    if (name.find_first_of(L"/\\:\"<>|?*") != name.npos ||
        std::any_of(name.begin(), name.end(), [](wchar_t c) { return c < 32; })) return false;
    auto base = name.substr(0, name.find(L'.'));
    while (!base.empty() && base.back() == L' ') base.remove_suffix(1);
    for (auto device : {L"CON", L"AUX", L"PRN", L"NUL", L"CONIN$", L"CONOUT$"})
        if (Compare(base, device) == 0) return false;
    if (base.size() == 4 && (Compare(base.substr(0, 3), L"COM") == 0 || Compare(base.substr(0, 3), L"LPT") == 0))
        return std::wstring_view(L"0123456789\u00b9\u00b2\u00b3").find(base.back()) == base.npos;
    return true;
}

// The host supplies a trusted parent directory. Keep the plugin directory open
// without delete sharing for the scan, and never follow a link at either leaf.
struct Directory {
    std::filesystem::path root;
    Handle handle;
    std::map<std::wstring, bool, FileLess> regular;
    bool ok{}, manifests{};

    explicit Directory(const std::filesystem::path& path, bool probeOnly = false) : root(path),
        handle{CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr)} {
        BY_HANDLE_FILE_INFORMATION info{};
        if (handle.value == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(handle.value, &info) ||
            (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != FILE_ATTRIBUTE_DIRECTORY)
            return;
        std::error_code ec;
        for (std::filesystem::directory_iterator it(path, ec), end; !ec && it != end; it.increment(ec)) {
            const auto name = it->path().filename().wstring();
            if (EndsWith(name, kSuffix)) manifests = true;
            else if (probeOnly || !EndsWith(name, L".asi")) continue;
            if (probeOnly) break;
            auto [entry, unique] = regular.emplace(name, false);
            const DWORD attr = GetFileAttributesW(it->path().c_str());
            entry->second = unique && attr != INVALID_FILE_ATTRIBUTES && !(attr & kUnsafeFile);
        }
        ok = !ec;
    }
};

std::string ReadFileBytes(const std::filesystem::path& path, std::string& bytes) {
    Handle f{CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                         FILE_FLAG_OPEN_REPARSE_POINT, nullptr)};
    BY_HANDLE_FILE_INFORMATION info{};
    if (f.value == INVALID_HANDLE_VALUE || GetFileType(f.value) != FILE_TYPE_DISK ||
        !GetFileInformationByHandle(f.value, &info) || (info.dwFileAttributes & kUnsafeFile))
        return "unreadable or unsafe manifest";
    if (info.nFileSizeHigh || info.nFileSizeLow > kMaxBytes) return "manifest exceeds 64 KiB";
    bytes.resize(info.nFileSizeLow);
    DWORD read = 0;
    if (!ReadFile(f.value, bytes.data(), info.nFileSizeLow, &read, nullptr) || read != info.nFileSizeLow)
        return "manifest read failed";
    return {};
}

std::string Lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

bool Identifier(std::string_view s) {
    if (s.empty() || s.size() > 64) return false;
    for (std::size_t i = 0; i < s.size(); ++i) {
        const auto c = s[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) continue;
        if (i == 0 || (c != '.' && c != '-' && c != '_')) return false;
    }
    return true;
}

std::string IdFromStem(std::wstring_view stem) {
    char utf8[1024];
    const int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, stem.data(), static_cast<int>(stem.size()),
                                      utf8, sizeof(utf8), nullptr, nullptr);
    if (n <= 0) return {};
    auto id = Lower(std::string(utf8, n));
    // Preserve legacy names with spaces and non-ASCII characters. They cannot
    // collide with an explicit ID or be referenced until the owner declares one.
    return Identifier(id) ? id : "@" + id;
}

bool Number(std::string_view s, std::uint32_t& out) {
    if (s.empty() || (s.size() > 1 && s.front() == '0')) return false;
    const auto end = s.data() + s.size();
    auto result = std::from_chars(s.data(), end, out);
    return result.ec == std::errc{} && result.ptr == end;
}

template<std::size_t N>
bool Components(std::string_view s, std::array<std::uint32_t, N>& out) {
    for (std::size_t i = 0; i < N; ++i) {
        const auto split = s.find('.');
        if ((split == s.npos) != (i == N - 1) || !Number(s.substr(0, split), out[i])) return false;
        if (split != s.npos) s.remove_prefix(split + 1);
    }
    return true;
}

std::string Format(const Version& v) {
    return std::to_string(v[0]) + "." + std::to_string(v[1]) + "." + std::to_string(v[2]);
}

// The shared JSON reader accepts partial hex escapes. Validate escapes before
// decoding so an invalid token cannot silently become a valid ID or field name.
bool ValidEscapes(std::string_view text) {
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '\\') continue;
        if (++i == text.size()) return false;
        if (text[i] != 'u') continue;
        for (int digit = 0; digit < 4; ++digit) {
            if (++i == text.size() || std::string_view("0123456789abcdefABCDEF").find(text[i]) == text.npos)
                return false;
        }
    }
    return true;
}

struct Candidate {
    Entry entry;
    Version version{};
    std::map<std::string, Version> minimum;
    std::vector<std::string> conflicts;
    std::array<std::uint32_t, 2> abi{};
    std::set<std::uint32_t> builds;
    bool enabled{true};

    void Reject(std::string reason) {
        if (entry.reason.empty()) entry.reason = std::move(reason);
    }
};

bool IdentifierList(const Value& value, std::vector<std::string>& list) {
    if (value.kind != Value::Kind::Array || value.items.size() > kMaxItems) return false;
    for (const auto& item : value.items) {
        if (!item.IsString() || !Identifier(item.str)) return false;
        list.push_back(Lower(item.str));
    }
    std::sort(list.begin(), list.end());
    return std::adjacent_find(list.begin(), list.end()) == list.end();
}

std::string ParseManifest(std::string_view text, Candidate& item) {
    if (text.starts_with("\xef\xbb\xbf")) text.remove_prefix(3);
    if (!ValidEscapes(text)) return "invalid JSON escape";
    std::string error;
    auto root = json::Parse(text, &error);
    if (!root) return "invalid JSON: " + error;
    if (!root->IsObject()) return "manifest must be a JSON object";
    Entry& e = item.entry;
    std::set<std::string_view> fields;
    for (const auto& [key, value] : root->members) {
        if (!Identifier(key)) return "invalid manifest field name";
        if (!fields.insert(key).second) return "duplicate manifest field: " + key;
        if (key == "id") {
            if (!value.IsString() || !Identifier(value.str)) return "invalid plugin ID";
            e.id = Lower(value.str);
        } else if (key == "version") {
            if (!value.IsString() || !Components(value.str, item.version)) return "invalid version, expected X.Y.Z";
            e.version = value.str;
        } else if (key == "enabled") {
            if (value.kind != Value::Kind::Bool) return "enabled must be a boolean";
            item.enabled = value.b;
        } else if (key == "api") {
            if (!value.IsString() || (value.str != "auto" && value.str != "shvi" && value.str != "vise"))
                return "api must be auto, shvi or vise";
            e.api = value.str;
        } else if (key == "minAbi") {
            if (!value.IsString() || !Components(value.str, item.abi) || !item.abi[0])
                return "invalid minAbi, expected major.minor";
        } else if (key == "gameBuild" || key == "gameBuilds") {
            if (!item.builds.empty()) return "choose either gameBuild or gameBuilds";
            auto add = [&](const Value& v) {
                std::uint32_t build{};
                return v.kind == Value::Kind::Number && Number(v.str, build) && build &&
                       item.builds.insert(build).second;
            };
            if (key == "gameBuild") {
                if (!add(value)) return "gameBuild must be a positive 32-bit integer";
            } else if (value.kind != Value::Kind::Array || value.items.empty() || value.items.size() > 32 ||
                       !std::all_of(value.items.begin(), value.items.end(), add)) {
                return "gameBuilds requires 1 to 32 distinct positive 32-bit integers";
            }
        } else if (key == "capabilities") {
            if (!IdentifierList(value, e.capabilities)) return "invalid or duplicate capabilities";
        } else if (key == "conflicts") {
            if (!IdentifierList(value, item.conflicts)) return "invalid or duplicate conflicts";
        } else if (key == "dependencies") {
            if (!value.IsObject() || value.members.size() > kMaxItems) return "invalid dependencies object";
            for (const auto& [id, requirement] : value.members) {
                if (!Identifier(id)) return "invalid dependency ID";
                Version version{};
                if (!requirement.IsString() || (requirement.str != "*" && !Components(requirement.str, version)))
                    return "invalid minimum version for " + id;
                if (!item.minimum.emplace(Lower(id), version).second) return "duplicate dependency: " + id;
            }
        } else {
            return "unknown manifest field: " + key;
        }
    }
    for (const auto& id : item.conflicts) {
        if (id == e.id) return "plugin conflicts with itself";
        if (item.minimum.contains(id)) return "dependency also listed as conflict: " + id;
    }
    for (const auto& dep : item.minimum) e.dependencies.push_back(dep.first);
    return {};
}

std::string Inspect(const Directory& directory, Candidate& item) {
    Entry& e = item.entry;
    if (!SafeName(e.name)) return "unsafe plugin file name";
    const auto f = directory.regular.find(e.name);
    if (f == directory.regular.end() || !f->second) return "missing, linked or ambiguous ASI file";
    e.name = f->first;
    const auto stem = e.name.substr(0, e.name.size() - 4);
    e.id = IdFromStem(stem);
    e.version = "0.0.0";
    if (e.id.empty()) return "invalid Unicode in plugin name";
    const auto manifest = directory.regular.find(stem + std::wstring(kSuffix));
    if (manifest == directory.regular.end()) return {};
    e.hasManifest = true;
    if (!manifest->second) return "linked or ambiguous manifest";
    std::string bytes;
    if (auto error = ReadFileBytes(directory.root / manifest->first, bytes); !error.empty()) return error;
    return ParseManifest(bytes, item);
}

using Index = std::map<std::string, std::size_t>;

void CheckRequirements(Candidate& item, const Host& host, const std::set<std::string>& capabilities) {
    const auto [major, minor] = item.abi;
    if (major && (major != host.abiMajor || minor > host.abiMinor))
        item.Reject("requires host ABI " + std::to_string(major) + "." + std::to_string(minor));
    for (const auto& cap : item.entry.capabilities)
        if (!capabilities.contains(cap)) item.Reject("missing host capability: " + cap);
}

// First solve dependencies. Missing or incompatible plugins and dependency
// cycles cannot veto otherwise independent plugins by declaring conflicts.
std::vector<std::size_t> Resolve(std::vector<Candidate>& items, const Index& ids) {
    const auto count = items.size();
    std::vector<std::vector<std::size_t>> users(count);
    std::vector<std::size_t> pending(count);
    for (std::size_t i = 0; i < count; ++i) {
        auto& item = items[i];
        if (!item.entry.reason.empty()) continue;
        for (const auto& [id, version] : item.minimum) {
            auto it = ids.find(id);
            if (it == ids.end()) {
                item.Reject("missing or disabled dependency: " + id);
                break;
            }
            const auto& dep = items[it->second];
            if (dep.version < version) {
                item.Reject("requires " + id + " >= " + Format(version) + ", found " + dep.entry.version);
                break;
            }
            users[it->second].push_back(i);
            ++pending[i];
        }
    }

    auto propagate = [&] {
        std::vector<std::size_t> queue;
        for (std::size_t i = 0; i < count; ++i)
            if (!items[i].entry.reason.empty()) queue.push_back(i);
        for (std::size_t n = 0; n < queue.size(); ++n) {
            const auto parent = queue[n];
            for (auto child : users[parent]) {
                if (!items[child].entry.reason.empty()) continue;
                items[child].Reject("dependency unavailable: " + items[parent].entry.id);
                queue.push_back(child);
            }
        }
    };
    propagate();

    // Indices are in file name order. Always take the first currently ready ASI.
    std::set<std::size_t> ready;
    for (std::size_t i = 0; i < count; ++i)
        if (!pending[i] && items[i].entry.reason.empty()) ready.insert(i);
    std::vector<std::size_t> order;
    while (!ready.empty()) {
        const auto index = *ready.begin();
        ready.erase(ready.begin());
        order.push_back(index);
        for (auto child : users[index])
            if (items[child].entry.reason.empty() && !--pending[child]) ready.insert(child);
    }

    // Every remaining node has a dependency that is itself waiting. Follow
    // one such edge at a time, without recursion even for deep dependency chains.
    std::vector<bool> visited(count);
    for (std::size_t i = 0; i < count; ++i) {
        if (!pending[i] || !items[i].entry.reason.empty() || visited[i]) continue;
        std::vector<std::size_t> path;
        auto current = i;
        while (!visited[current]) {
            visited[current] = true;
            path.push_back(current);
            for (const auto& id : items[current].entry.dependencies) {
                const auto next = ids.at(id);
                if (pending[next]) {
                    current = next;
                    break;
                }
            }
        }
        auto cycle = std::find(path.begin(), path.end(), current);
        for (; cycle != path.end(); ++cycle)
            items[*cycle].Reject("dependency cycle involving " + items[current].entry.id);
    }

    // Conflicts are symmetric. Decide all pairs against the same viable set
    // before rejecting either endpoint, independent of declaration order.
    std::vector<std::string> blocked(count);
    for (auto i : order) {
        for (const auto& id : items[i].conflicts) {
            auto other = ids.find(id);
            if (other == ids.end() || !items[other->second].entry.reason.empty() || pending[other->second]) continue;
            const auto j = other->second;
            if (blocked[i].empty()) blocked[i] = "conflicts with " + id;
            if (blocked[j].empty()) blocked[j] = "conflicts with " + items[i].entry.id;
        }
    }
    for (auto i : order)
        if (!blocked[i].empty()) items[i].Reject(std::move(blocked[i]));
    propagate();
    return order;
}

}  // namespace

bool HasManifests(const std::filesystem::path& directory) {
    const Directory scan(directory, true);
    return !scan.ok || scan.manifests;
}

std::string LegacyId(std::wstring_view fileName) {
    if (!SafeName(fileName)) return {};
    return IdFromStem(fileName.substr(0, fileName.size() - 4));
}

Plan BuildPlan(const std::filesystem::path& directory, const std::vector<std::wstring>& names, const Host& host) {
    const Directory scan(directory);
    Plan plan;
    plan.hasManifests = !scan.ok || scan.manifests;
    std::vector<Candidate> items(names.size());
    for (std::size_t i = 0; i < names.size(); ++i) items[i].entry.name = names[i];
    std::sort(items.begin(), items.end(), [](const Candidate& a, const Candidate& b) {
        const int order = Compare(a.entry.name, b.entry.name);
        return order == 0 ? a.entry.name < b.entry.name : order < 0;
    });

    Index ids;
    std::set<std::string> capabilities;
    for (const auto& name : host.capabilities) capabilities.insert(Lower(name));
    const bool portable = capabilities.contains("host.portable");
    for (std::size_t i = 0; i < items.size(); ++i) {
        auto& item = items[i];
        Entry& e = item.entry;
        if (!scan.ok) item.Reject("plugin directory unavailable or linked");
        else if ((i && Compare(e.name, items[i - 1].entry.name) == 0) ||
                 (i + 1 < items.size() && Compare(e.name, items[i + 1].entry.name) == 0))
            item.Reject("duplicate plugin file name");
        else item.Reject(Inspect(scan, item));
        if (!e.reason.empty()) continue;
        if (!item.enabled) {
            item.Reject("disabled by manifest");
            continue;
        }
        // Ineligible interfaces cannot reserve an ID or veto another plugin.
        if (portable && !std::binary_search(e.capabilities.begin(), e.capabilities.end(), "host.portable")) {
            item.Reject("Requires explicit host.portable opt-in");
            continue;
        }
        if (e.api == "vise" && !host.allowViseGuest) {
            item.Reject("VISE already owns this guest API");
            continue;
        }
        // Select a build-specific provider before reserving its public ID.
        // Overlapping variants are still rejected as ambiguous.
        if (!item.builds.empty() && !item.builds.contains(host.gameBuild)) {
            item.Reject(item.builds.size() == 1 ?
                "requires game build " + std::to_string(*item.builds.begin()) :
                "no plugin variant for game build " + std::to_string(host.gameBuild));
            continue;
        }
        // Runner-specific providers can share a public ID. Apply host identity
        // before deduplication, just like the build filter above.
        for (const auto& cap : e.capabilities) {
            if (cap.starts_with("host.") && !capabilities.contains(cap)) {
                item.Reject("missing host capability: " + cap);
                break;
            }
        }
        if (!e.reason.empty()) continue;
        const auto [it, inserted] = ids.emplace(e.id, i);
        if (!inserted) {
            item.Reject("duplicate plugin ID: " + e.id);
            items[it->second].Reject(e.reason);
        }
    }
    for (auto& item : items)
        if (item.entry.reason.empty()) CheckRequirements(item, host, capabilities);

    const auto order = Resolve(items, ids);
    for (auto i : order)
        if (items[i].entry.reason.empty()) plan.load.push_back(std::move(items[i].entry));
    for (auto& item : items)
        if (!item.entry.reason.empty()) plan.rejected.push_back(std::move(item.entry));
    return plan;
}

}  // namespace shvi::plugins
