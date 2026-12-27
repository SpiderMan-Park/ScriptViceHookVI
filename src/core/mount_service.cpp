// Read-only, explicitly queried mount for an offline host. No system file redirection.
#include "mount_service.h"
#include "game_mount_policy.h"
#include "json.h"
#include "log.h"

#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <cstring>
#include <filesystem>
#include <map>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <set>
#include <shared_mutex>
#include <string_view>
#include <utility>
#include <vector>

#pragma comment(lib, "bcrypt.lib")

namespace shvi::mount {
namespace {

using Summary = shvi_mount_summary_v1;
using Info = shvi_mount_info_v1;
using Digest = std::array<unsigned char, 32>;
using Value = json::Value;
using Kind = Value::Kind;
using View = std::string_view;
using Wide = std::wstring_view;
constexpr uint64_t GiB = uint64_t{1} << 30;
constexpr DWORD chunkBytes = 256 * 1024;
constexpr DWORD receiptLimit = 8 * 1024 * 1024;

struct Failure {
    int code;
    std::string detail;
};

void Require(bool ok, int code, const char* detail) {
    if (!ok) throw Failure{code, detail};
}
void Receipt(bool ok) {
    Require(ok, SHVI_MOUNT_E_RECEIPT, "Invalid or inconsistent stage receipt.");
}

bool Alnum(char ch) {
    return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z');
}
bool PackId(View id) {
    return !id.empty() && id.size() < 64 && Alnum(id.front()) && id.back() != '.' &&
           std::all_of(id.begin(), id.end(), [](char c) { return Alnum(c) || c == '_' || c == '-' || c == '.'; });
}

// Apply the same local DOS path restrictions as the data pack service.
bool Component(Wide name) {
    if (name.empty() || name.size() > 255 || name.front() == L' ' || name.back() == L' ' || name.back() == L'.' ||
        name.find_first_of(L"/\\:*?\"<>|") != name.npos ||
        std::any_of(name.begin(), name.end(), [](wchar_t c) { return c < 32; })) return false;
    auto base = name.substr(0, name.find('.'));
    while (!base.empty() && base.back() == L' ') base.remove_suffix(1);
    auto same = [base](const wchar_t* s) {
        return CompareStringOrdinal(base.data(), static_cast<int>(base.size()), s, -1, TRUE) == CSTR_EQUAL;
    };
    if (same(L"CON") || same(L"PRN") || same(L"AUX") || same(L"NUL") || same(L"CONIN$") || same(L"CONOUT$"))
        return false;
    return !(base.size() == 4 && Wide(L"0123456789\u00b9\u00b2\u00b3").find(base[3]) != base.npos &&
             (CompareStringOrdinal(base.data(), 3, L"COM", 3, TRUE) == CSTR_EQUAL ||
              CompareStringOrdinal(base.data(), 3, L"LPT", 3, TRUE) == CSTR_EQUAL));
}

bool VirtualPath(View path) {
    if (path.empty() || path.size() >= SHVI_MOUNT_PATH_CAPACITY) return false;
    const auto first = path.find('/');
    const auto root = path.substr(0, first);
    if (first == View::npos || (root != "stream" && root != "platform" && root != "common")) return false;
    path.remove_prefix(first + 1);
    for (int depth = 1; depth < 16; ++depth) {
        const auto slash = path.find('/');
        const auto part = path.substr(0, slash);
        if (part.empty() || part.front() == '.' || (slash != View::npos && root == "stream")) return false;
        for (char ch : part)
            if (!Alnum(ch) && ch != '+' && ch != '-' && ch != '_' && !(ch == '.' && slash == View::npos))
                return false;
        if (!Component(std::wstring(part.begin(), part.end()))) return false;
        if (slash == View::npos) {
            const auto dot = part.rfind('.');
            if (dot == View::npos) return false;
            const auto ext = part.substr(dot + 1);
            return ext == "meta" || ext == "xml" || ext == "dat" ||
                   (ext.size() >= 2 && ext.size() <= 9 && ext.front() == 'z' && ext != "zsh" && ext != "zip" &&
                    std::all_of(ext.begin() + 1, ext.end(), Alnum));
        }
        path.remove_prefix(slash + 1);
    }
    return false;
}

struct Stamp {
    uint64_t bytes, index, created, written;
    DWORD volume;
    bool operator==(const Stamp&) const = default;
};

uint64_t Pair(DWORD hi, DWORD lo) { return (uint64_t{hi} << 32) | lo; }

Stamp Inspect(HANDLE handle, bool directory) {
    BY_HANDLE_FILE_INFORMATION data{};
    Require(GetFileInformationByHandle(handle, &data) != FALSE, SHVI_MOUNT_E_IO, "Cannot inspect stage entry.");
    constexpr DWORD forbidden = FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE | FILE_ATTRIBUTE_OFFLINE;
    Require(!(data.dwFileAttributes & forbidden) && GetFileType(handle) == FILE_TYPE_DISK &&
            !!(data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == directory &&
            (directory || data.nNumberOfLinks == 1), SHVI_MOUNT_E_UNSAFE, "Unsafe stage entry or link.");
    return {Pair(data.nFileSizeHigh, data.nFileSizeLow), Pair(data.nFileIndexHigh, data.nFileIndexLow),
            Pair(data.ftCreationTime.dwHighDateTime, data.ftCreationTime.dwLowDateTime),
            Pair(data.ftLastWriteTime.dwHighDateTime, data.ftLastWriteTime.dwLowDateTime), data.dwVolumeSerialNumber};
}

struct Handle {
    HANDLE value;
    explicit Handle(HANDLE h) : value(h) {}
    Handle(const Handle&) = delete;
    Handle(Handle&& other) noexcept : value(std::exchange(other.value, INVALID_HANDLE_VALUE)) {}
    ~Handle() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); }
};

// Do not reopen by path between validation and reading. Keep a read-only
// handle to each parent until the child open and read have both finished.
Handle Open(const std::wstring& path, bool directory, Stamp* stamp = nullptr) {
    Require(path.size() < 32767, SHVI_MOUNT_E_LIMIT, "Stage path too long.");
    Handle h(CreateFileW(path.c_str(), directory ? FILE_READ_ATTRIBUTES : GENERIC_READ,
                         FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                         FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_NO_RECALL, nullptr));
    if (h.value == INVALID_HANDLE_VALUE) {
        const auto code = GetLastError();
        if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND)
            throw Failure{SHVI_MOUNT_E_NOT_FOUND, "Missing stage or receipt."};
        throw Failure{SHVI_MOUNT_E_IO, "Cannot open stage entry."};
    }
    auto identity = Inspect(h.value, directory);
    if (stamp) *stamp = identity;
    std::wstring normalized(path.size() + 1, L'\0');
    DWORD n = GetFinalPathNameByHandleW(h.value, normalized.data(), static_cast<DWORD>(normalized.size()),
                                       FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    Require(n && n == path.size() && CompareStringOrdinal(normalized.data(), static_cast<int>(n),
            path.c_str(), static_cast<int>(n), TRUE) == CSTR_EQUAL, SHVI_MOUNT_E_UNSAFE, "Unresolved path alias.");
    return h;
}

struct Directory {
    std::vector<Handle> held;
    std::wstring path;
    explicit Directory(Wide root) {
        Require(root.size() >= 4 && root.size() <= 30000 &&
                ((root[0] >= L'A' && root[0] <= L'Z') || (root[0] >= L'a' && root[0] <= L'z')) &&
                root[1] == L':' && (root[2] == L'\\' || root[2] == L'/'),
                SHVI_MOUNT_E_UNSAFE, "Expected absolute local root.");
        auto tail = root.substr(3);
        while (!tail.empty()) {
            const auto slash = tail.find_first_of(L"\\/");
            Require(Component(tail.substr(0, slash)), SHVI_MOUNT_E_UNSAFE, "Unsafe root component.");
            if (slash == Wide::npos) break;
            tail.remove_prefix(slash + 1);
        }
        const std::wstring drive{root[0], L':', L'\\'};
        const auto type = GetDriveTypeW(drive.c_str());
        Require(type == DRIVE_FIXED || type == DRIVE_REMOVABLE || type == DRIVE_RAMDISK,
                SHVI_MOUNT_E_UNSAFE, "Local volume required.");
        path = L"\\\\?\\" + drive;
        held.push_back(Open(path, true));
        root.remove_prefix(3);
        while (!root.empty()) {
            const auto slash = root.find_first_of(L"/\\");
            Descend(root.substr(0, slash));
            if (slash == Wide::npos) break;
            root.remove_prefix(slash + 1);
        }
    }
    void Descend(Wide component) {
        Require(Component(component), SHVI_MOUNT_E_UNSAFE, "Unsafe path component.");
        if (path.back() != L'\\') path.push_back(L'\\');
        path.append(component);
        held.push_back(Open(path, true));
    }
};

void ReadExact(HANDLE file, void* dst, DWORD n) {
    DWORD got = 0;
    Require(ReadFile(file, dst, n, &got, nullptr) && got == n, SHVI_MOUNT_E_IO, "Incomplete stage read.");
}

// CNG supports incremental SHA-256, so file size does not determine buffer size.
struct Sha {
    BCRYPT_HASH_HANDLE hash = nullptr;
    explicit Sha(BCRYPT_ALG_HANDLE algorithm) {
        Require(BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) >= 0,
                SHVI_E_FAILED, "Cannot create hash.");
    }
    Sha(const Sha&) = delete;
    ~Sha() { BCryptDestroyHash(hash); }
    void Update(unsigned char* data, DWORD count) const {
        Require(BCryptHashData(hash, data, count, 0) >= 0, SHVI_E_FAILED, "Hash update failed.");
    }
    Digest Finish() const {
        Digest out{};
        Require(BCryptFinishHash(hash, out.data(), static_cast<ULONG>(out.size()), 0) >= 0,
                SHVI_E_FAILED, "Hash finalization failed.");
        return out;
    }
};

struct Algorithm {
    BCRYPT_ALG_HANDLE handle = nullptr;
    Algorithm() {
        Require(BCryptOpenAlgorithmProvider(&handle, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0,
                SHVI_E_FAILED, "Cannot open SHA-256 provider.");
    }
    Algorithm(const Algorithm&) = delete;
    ~Algorithm() { BCryptCloseAlgorithmProvider(handle, 0); }
    Digest Hash(unsigned char* bytes, DWORD n) const {
        Sha sha(handle);
        sha.Update(bytes, n);
        return sha.Finish();
    }
};

struct File {
    Info info{};
    Stamp stamp{};
    std::string source;
    std::vector<Digest> chunks;
};

struct Catalog {
    std::wstring root;
    Summary summary{};
    Stamp receipt{};
    std::unique_ptr<Algorithm> algorithm;
    std::vector<File> files;
    std::vector<Handle> pins;
    bool loose = false;
};

void Fields(const Value& object, std::initializer_list<View> fields) {
    Receipt(object.IsObject() && object.members.size() == fields.size());
    for (auto key : fields) Receipt(object.Get(key) != nullptr);
}

uint64_t Count(const Value& source) {
    const auto& text = source.str;
    Receipt(source.kind == Kind::Number && !text.empty() && (text.size() == 1 || text[0] != '0'));
    uint64_t value = 0;
    const auto end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, value);
    Receipt(parsed.ec == std::errc{} && parsed.ptr == end);
    return value;
}

// mount.py writes ASCII identifiers and paths without escapes. Bound the
// number of JSON nodes before passing untrusted input to the shared parser.
void ParseReceipt(Catalog& c, View text) {
    std::size_t tokens = 0;
    for (char ch : text) {
        Receipt((ch >= ' ' && ch <= '~' && ch != '\\') || ch == '\n' || ch == '\r' || ch == '\t');
        if (ch == ',' || ch == '{' || ch == '[')
            Require(++tokens <= 100000, SHVI_MOUNT_E_LIMIT, "Receipt token limit exceeded.");
    }
    const auto json = json::Parse(text);
    Receipt(json.has_value());
    const auto& root = *json;
    Fields(root, {"game_build", "files", "stream", "total_bytes", "title_id", "external_required",
                  "external_verified", "compared", "staged", "runtime_verified", "entries"});
    auto& summary = c.summary;
    Require(Count(*root.Get("game_build")) == summary.game_build, SHVI_MOUNT_E_BUILD, "Stage build mismatch.");
    const auto& entries = *root.Get("entries");
    Receipt(entries.kind == Kind::Array && !entries.items.empty() && Count(*root.Get("files")) == entries.items.size());
    Require(entries.items.size() <= SHVI_MOUNT_MAX_FILES, SHVI_MOUNT_E_LIMIT, "Too many stage files.");
    const auto& staged = *root.Get("staged");
    const auto& runtime = *root.Get("runtime_verified");
    Receipt(staged.kind == Kind::Bool && staged.b && runtime.kind == Kind::Bool && !runtime.b &&
            Count(*root.Get("compared")) == 0);
    const auto external = Count(*root.Get("external_required"));
    const auto& title = *root.Get("title_id");
    Receipt(external <= 8192 && external == Count(*root.Get("external_verified")));
    if (external) {
        Receipt(title.IsString() && PackId(title.str));
        strcpy_s(summary.title_id, title.str.c_str());
        summary.external_verified = static_cast<uint32_t>(external);
    } else Receipt(title.kind == Kind::Null);
    size_t owners = 0;
    c.files.reserve(entries.items.size());
    for (const auto& entry : entries.items) {
        Fields(entry, {"path", "owners", "sha256", "bytes"});
        const auto& name = *entry.Get("path");
        const auto& hash = *entry.Get("sha256");
        const auto& ids = *entry.Get("owners");
        const auto bytes = Count(*entry.Get("bytes"));
        Require(name.IsString() && VirtualPath(name.str), SHVI_MOUNT_E_UNSAFE, "Unsupported or unsafe virtual path.");
        Receipt(hash.IsString() && hash.str.size() == 64 && hash.str.find_first_not_of("0123456789abcdef") == View::npos);
        Receipt(ids.kind == Kind::Array && !ids.items.empty() && bytes > 0);
        owners += ids.items.size();
        Require(owners <= 32768 && bytes <= 16 * GiB && summary.total_bytes <= 64 * GiB - bytes,
                SHVI_MOUNT_E_LIMIT, "Stage file, byte or owner limit exceeded.");
        std::set<View> unique;
        for (const auto& id : ids.items) {
            Receipt(id.IsString() && PackId(id.str));
            unique.emplace(id.str);
        }
        auto& f = c.files.emplace_back();
        f.info.generation = summary.generation;
        f.info.bytes = bytes;
        f.info.owners = static_cast<uint32_t>(unique.size());
        strcpy_s(f.info.path, name.str.c_str());
        strcpy_s(f.info.sha256, hash.str.c_str());
        summary.total_bytes += bytes;
        if (name.str.starts_with("stream/")) ++summary.stream_count;
    }
    Receipt(Count(*root.Get("total_bytes")) == summary.total_bytes && Count(*root.Get("stream")) == summary.stream_count);
    std::sort(c.files.begin(), c.files.end(), [](const File& a, const File& b) {
        return std::strcmp(a.info.path, b.info.path) < 0;
    });
    for (size_t i = 1; i < c.files.size(); ++i)
        Receipt(std::strcmp(c.files[i-1].info.path, c.files[i].info.path) != 0);
    summary.file_count = static_cast<uint32_t>(c.files.size());
}


template<class Files>
auto Lower(Files& files, View name) {
    return std::lower_bound(files.begin(), files.end(), name, [](const File& file, View key) {
        return View(file.info.path) < key;
    });
}

bool MatchesDigest(const Digest& digest, View expected) {
    constexpr char hex[] = "0123456789abcdef";
    if (expected.size() != 2 * digest.size()) return false;
    for (size_t i = 0; i < digest.size(); ++i)
        if (hex[digest[i] >> 4] != expected[2*i] || hex[digest[i] & 15] != expected[2*i+1]) return false;
    return true;
}

Handle Verify(Catalog& c, File& f, const std::wstring& path, std::vector<unsigned char>& buffer) {
    const auto& algorithm = *c.algorithm;
    Require(f.chunks.empty(), SHVI_MOUNT_E_RECEIPT, "Duplicate path.");
    Handle data = Open(path, false, &f.stamp);
    if (c.loose) {
        Require(f.stamp.bytes >= 16 && f.stamp.bytes <= game_mount::modBudget - c.summary.total_bytes,
                SHVI_MOUNT_E_LIMIT, "Short resource or mod exceeds 1 GiB.");
        f.info.bytes = f.stamp.bytes;
        c.summary.total_bytes += f.info.bytes;
        const auto utf8 = std::filesystem::path(path.substr(4)).u8string();
        Require(utf8.size() <= game_mount::sourceLimit, SHVI_MOUNT_E_LIMIT, "Local path exceeds 250 UTF-8 bytes.");
        f.source.assign(reinterpret_cast<const char*>(utf8.data()),utf8.size());
    }
    Require(f.stamp.bytes == f.info.bytes, SHVI_MOUNT_E_INTEGRITY, "Staged file size mismatch.");
    Sha whole(algorithm.handle);
    f.chunks.reserve(static_cast<size_t>((f.stamp.bytes + chunkBytes - 1) / chunkBytes));
    for (uint64_t left = f.stamp.bytes; left; ) {
        const auto count = static_cast<DWORD>((std::min)(left, uint64_t{chunkBytes}));
        ReadExact(data.value, buffer.data(), count);
        if (c.loose && f.chunks.empty()) {
            const View key(f.info.path);
            if (key.starts_with("stream/")) {
                const uint32_t type = key.ends_with(".zkit") ? 0x1f03 : key.ends_with(".zdd") ? 0x1fb1 :
                                      key.ends_with(".zfid") ? 0x1f0b : key.ends_with(".zcd") ? 0x1f41 : 0x1f6a;
                if(type==0x1f41)
                    Require(count==f.stamp.bytes&&game_mount::ClipPage(key,buffer.data(),count),
                            SHVI_MOUNT_E_INTEGRITY,"Invalid ClipStore page or dictionary index.");
                Require(!std::memcmp(buffer.data(),"RSC8",4) && !std::memcmp(buffer.data()+4,&type,4),
                        SHVI_MOUNT_E_INTEGRITY,"Wrong Scarlett resource signature or type.");
            } else {
                const auto size=(uint32_t{buffer[4]}<<24) | (uint32_t{buffer[5]}<<16) |
                                (uint32_t{buffer[6]}<<8) | buffer[7];
                Require(!std::memcmp(buffer.data(),"PSIN",4) && size>=16 && size<=f.stamp.bytes,
                        SHVI_MOUNT_E_INTEGRITY,"Invalid PSIN signature or section length.");
            }
        }
        whole.Update(buffer.data(), count);
        f.chunks.push_back(algorithm.Hash(buffer.data(), count));
        left -= count;
    }
    Require(Inspect(data.value, false) == f.stamp, SHVI_MOUNT_E_STALE, "File changed while verifying.");
    const auto digest=whole.Finish();
    if (c.loose) {
        constexpr char hex[]="0123456789abcdef";
        for (size_t i=0;i<digest.size();++i) {
            f.info.sha256[2*i]=hex[digest[i]>>4];
            f.info.sha256[2*i+1]=hex[digest[i]&15];
        }
    } else Require(MatchesDigest(digest, f.info.sha256), SHVI_MOUNT_E_INTEGRITY, "Staged file digest mismatch.");
    return data;
}

struct Search {
    HANDLE handle;
    ~Search() { if (handle != INVALID_HANDLE_VALUE) FindClose(handle); }
};

// Receipt stages require exact case. Never descend on an unknown prefix.
void InspectTree(Catalog& c, const std::wstring& directory, const std::string& prefix,
                 std::vector<unsigned char>& buffer) {
    WIN32_FIND_DATAW item{};
    Search search{FindFirstFileW((directory + L"\\*").c_str(), &item)};
    Require(search.handle != INVALID_HANDLE_VALUE, SHVI_MOUNT_E_IO, "Cannot enumerate Mount.");
    do {
        const Wide leaf = item.cFileName;
        if (leaf == L"." || leaf == L"..") continue;
        Require(!(item.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && Component(leaf),
                SHVI_MOUNT_E_UNSAFE, "Unsafe Mount entry.");
        auto key = prefix;
        for (wchar_t ch : leaf) {
            Require(ch <= 127, SHVI_MOUNT_E_UNSAFE, "Non-ASCII Mount entry.");
            key.push_back(static_cast<char>(ch));
        }
        const auto path = directory + L"\\" + item.cFileName;
        if (item.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            key.push_back('/');
            auto it = Lower(c.files, key);
            if (it==c.files.end() || !View(it->info.path).starts_with(key))
                throw Failure{SHVI_MOUNT_E_RECEIPT,"Unexpected directory: "+key};
            auto pinned = Open(path, true);
            InspectTree(c, path, key, buffer);
            if (!c.pins.empty()) c.pins.push_back(std::move(pinned));
        } else {
            auto it = Lower(c.files, key);
            if (it==c.files.end() || key!=it->info.path)
                throw Failure{SHVI_MOUNT_E_RECEIPT,"Unexpected file: "+key};
            try {
                auto verified = Verify(c, *it, path, buffer);
                if (!c.pins.empty()) c.pins.push_back(std::move(verified));
            } catch (Failure& error) {
                error.detail += " " + key;
                throw;
            }
        }
    } while (FindNextFileW(search.handle, &item));
    Require(GetLastError() == ERROR_NO_MORE_FILES, SHVI_MOUNT_E_IO, "Interrupted Mount enumeration.");
}

Handle OpenReceipt(const Directory& root, Stamp& stamp) {
    try {
        return Open(root.path + L"\\receipt.json", false, &stamp);
    } catch (const Failure& error) {
        if (error.code != SHVI_MOUNT_E_NOT_FOUND) throw;
        // Neither file exists on a normal installation without a loose stage.
        const auto orphan = Open(root.path + L"\\Mount", true);
        throw Failure{SHVI_MOUNT_E_RECEIPT, "Mount requires a matching receipt.json."};
    }
}

void Scan(Catalog& c) {
    Require(c.summary.game_build != 0, SHVI_MOUNT_E_BUILD, "Missing host build.");
    Directory root(c.root);
    auto file = OpenReceipt(root, c.receipt);
    Require(c.receipt.bytes <= receiptLimit, SHVI_MOUNT_E_LIMIT, "Receipt exceeds 8 MiB.");
    Receipt(c.receipt.bytes != 0);
    std::string bytes(static_cast<size_t>(c.receipt.bytes), '\0');
    ReadExact(file.value, bytes.data(), static_cast<DWORD>(bytes.size()));
    c.algorithm = std::make_unique<Algorithm>();
    ParseReceipt(c, bytes);
    try {
        root.Descend(L"Mount");
    } catch (const Failure& error) {
        if (error.code != SHVI_MOUNT_E_NOT_FOUND) throw;
        throw Failure{SHVI_MOUNT_E_RECEIPT, "Receipt requires a matching Mount directory."};
    }
    std::vector<unsigned char> buffer(chunkBytes);
    InspectTree(c, root.path, "", buffer);
    for (const auto& f : c.files)
        if (f.chunks.empty()) throw Failure{SHVI_MOUNT_E_INTEGRITY, std::string("Missing file: ") + f.info.path};
    Require(Inspect(file.value, false) == c.receipt, SHVI_MOUNT_E_STALE, "Receipt changed during scan.");
    strcpy_s(c.summary.detail, "Verified loose files.");
}

#include "asset_folders.inc"

// Admission control keeps shutdown bounded by the in-flight reads. No read
// shares a file pointer with another reader, including reads of the same key.
std::mutex lifecycle, admission;
std::shared_mutex lock;
std::unique_ptr<Catalog> current;
uint64_t generation = 0;

template<class F>
int Access(F fn, bool diagnostic = false) noexcept {
    try {
        std::unique_lock enter(admission);
        std::shared_lock read(lock);
        enter.unlock();
        if (!current) return SHVI_E_NOT_READY;
        if (!diagnostic && current->summary.scan_status) return current->summary.scan_status;
        return fn(static_cast<const Catalog&>(*current));
    } catch (const Failure& e) {
        return e.code;
    } catch (...) {
        return SHVI_E_FAILED;
    }
}

int SummaryOf(Summary* out) noexcept {
    if (!out) return SHVI_E_INVALID_ARG;
    *out = {};
    return Access([&](const Catalog& c) {
        *out = c.summary;
        return SHVI_OK;
    }, true);
}

int Entry(uint32_t index, Info* out) noexcept {
    if (!out) return SHVI_E_INVALID_ARG;
    *out = {};
    return Access([&](const Catalog& c) {
        if (index >= c.files.size()) return SHVI_MOUNT_E_NOT_FOUND;
        *out = c.files[index].info;
        return SHVI_OK;
    });
}

const File& Lookup(const Catalog& c, const char* path) {
    const View key(path, strnlen_s(path, SHVI_MOUNT_PATH_CAPACITY));
    Require(VirtualPath(key), SHVI_E_INVALID_ARG, "Invalid virtual path.");
    auto it = Lower(c.files, key);
    Require(it != c.files.end() && key == it->info.path, SHVI_MOUNT_E_NOT_FOUND, "Unknown virtual path.");
    return *it;
}

int Find(const char* path, Info* out) noexcept {
    if (!out) return SHVI_E_INVALID_ARG;
    Info copy{};
    int rc = path ? Access([&](const Catalog& c) {
        copy = Lookup(c, path).info;
        return SHVI_OK;
    }) : SHVI_E_INVALID_ARG;
    *out = copy;
    return rc;
}

void CheckStamp(const Stamp& actual, const Stamp& expected) {
    Require(actual == expected, SHVI_MOUNT_E_STALE, "Stage identity changed.");
}

void ReadRange(const Catalog& c, const File& f, uint64_t offset, void* destination, uint32_t capacity,
               uint32_t* written) {
    Require(offset <= f.info.bytes, SHVI_E_INVALID_ARG, "Offset after EOF.");
    Stamp now{};
    std::optional<Handle> receipt;
    std::optional<Directory> parents;
    auto openSource = [&]() -> Handle {
        if (c.loose) {
            // The complete ancestor chain stays pinned in this generation.
            return Open(L"\\\\?\\" + std::filesystem::path(std::u8string(f.source.begin(),f.source.end())).wstring(),false,&now);
        }
        auto& root=parents.emplace(c.root);
        receipt.emplace(Open(root.path + L"\\receipt.json", false, &now));
        CheckStamp(now, c.receipt);
        root.Descend(L"Mount");
        View path = f.info.path;
        while (true) {
            const auto slash = path.find('/');
            if (slash == View::npos) break;
            const auto component = path.substr(0, slash);
            root.Descend(std::wstring(component.begin(), component.end()));
            path.remove_prefix(slash + 1);
        }
        return Open(root.path + L"\\" + std::wstring(path.begin(), path.end()), false, &now);
    };
    auto file = openSource();
    CheckStamp(now, f.stamp);
    const auto bytes = (std::min)(f.info.bytes - offset, uint64_t{capacity});
    if (!bytes) return;
    const auto begin = offset / chunkBytes * chunkBytes;
    const auto end = (std::min)(f.info.bytes, (offset + bytes + chunkBytes - 1) / chunkBytes * chunkBytes);
    LARGE_INTEGER pos{};
    pos.QuadPart = static_cast<LONGLONG>(begin);
    Require(SetFilePointerEx(file.value, pos, nullptr, FILE_BEGIN) != FALSE, SHVI_MOUNT_E_IO, "Seek failed.");
    std::vector<unsigned char> buffer(static_cast<size_t>(end - begin));
    ReadExact(file.value, buffer.data(), static_cast<DWORD>(buffer.size()));
    for (uint64_t at = begin; at < end; at += chunkBytes) {
        const auto n = static_cast<DWORD>((std::min)(end - at, uint64_t{chunkBytes}));
        const auto hash = c.algorithm->Hash(buffer.data() + (at - begin), n);
        Require(hash == f.chunks[at / chunkBytes], SHVI_MOUNT_E_STALE, "Changed payload bytes.");
    }
    CheckStamp(Inspect(file.value, false), f.stamp);
    if (receipt) CheckStamp(Inspect(receipt->value, false), c.receipt);
    std::memcpy(destination, buffer.data() + (offset - begin), static_cast<size_t>(bytes));
    *written = static_cast<uint32_t>(bytes);
}

int Read(const char* path, uint64_t expected, uint64_t offset, void* destination,
         uint32_t capacity, uint32_t* written) noexcept {
    if (!written) return SHVI_E_INVALID_ARG;
    *written = 0;
    if (!path || (capacity && !destination)) return SHVI_E_INVALID_ARG;
    if (capacity > SHVI_MOUNT_MAX_READ) return SHVI_MOUNT_E_LIMIT;
    return Access([&](const Catalog& c) {
        if (expected != c.summary.generation) return SHVI_MOUNT_E_STALE;
        const auto& f = Lookup(c, path);
        try {
            ReadRange(c, f, offset, destination, capacity, written);
        } catch (const Failure& e) {
            return e.code == SHVI_MOUNT_E_NOT_FOUND ? SHVI_MOUNT_E_STALE : e.code;
        }
        return SHVI_OK;
    });
}

constexpr shvi_mount_v1 api{sizeof(shvi_mount_v1), SHVI_MOUNT_ABI_MAJOR, SHVI_MOUNT_ABI_MINOR,
                            SummaryOf, Entry, Find, Read};

template<class Scanner>
int Publish(const std::wstring& shviDir, std::uint32_t build, Scanner scan) noexcept {
    try {
        std::lock_guard session(lifecycle);
        if (current) return SHVI_E_NOT_READY;
        auto next = std::make_unique<Catalog>();
        next->root = shviDir;
        next->summary.generation = ++generation;
        next->summary.game_build = build;
        try {
            scan(*next);
        } catch (const Failure& error) {
            // Expose only the failure. No path from a partially verified tree may survive.
            next = std::make_unique<Catalog>();
            next->summary.generation = generation;
            next->summary.game_build = build;
            next->summary.scan_status = error.code;
            strncpy_s(next->summary.detail, error.detail.c_str(), _TRUNCATE);
        }
        const int rc = next->summary.scan_status;
        std::lock_guard entering(admission);
        std::unique_lock publish(lock);
        current = std::move(next);
        return rc;
    } catch (...) {
        return SHVI_E_FAILED;
    }
}

} // namespace

int Start(const std::wstring& root, std::uint32_t build) noexcept {
    return Publish(root,build,Scan);
}
bool HasAssets(const std::wstring& root) noexcept {
    try {
        const auto attributes=GetFileAttributesW((root+L"\\assets").c_str());
        return attributes!=INVALID_FILE_ATTRIBUTES && (attributes&FILE_ATTRIBUTE_DIRECTORY) &&
               !(attributes&FILE_ATTRIBUTE_REPARSE_POINT);
    } catch (...) { return false; }
}
int StartAssets(const std::wstring& root, std::uint32_t build) noexcept {
    return Publish(root,build,ScanAssets);
}
std::string SourcePath(uint64_t expected, uint32_t index) {
    std::string result;
    Access([&](const Catalog& c) {
        if (c.loose && c.summary.generation==expected && index<c.files.size())
            result=c.files[index].source;
        return SHVI_OK;
    });
    return result;
}

void Stop() noexcept {
    std::lock_guard session(lifecycle);
    std::lock_guard entering(admission);
    std::unique_lock publish(lock);
    current.reset();
}

const shvi_mount_v1* Api() noexcept { return &api; }

} // namespace shvi::mount
