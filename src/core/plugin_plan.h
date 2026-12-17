#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace shvi::plugins {

struct Host {
    std::uint32_t abiMajor{}, abiMinor{}, gameBuild{};
    std::vector<std::string> capabilities;
    bool allowViseGuest{true};
};

struct Entry {
    std::wstring name;                      // Original ASI file name, never a path.
    std::string id, version;                // Lowercase ID and numeric major.minor.patch.
    std::vector<std::string> dependencies;  // IDs that must have initialized successfully.
    std::string reason;                     // Empty for loadable entries.
    bool hasManifest{};
    std::string api{"auto"};
    std::vector<std::string> capabilities;  // Sorted, lowercase host requirements.
};

struct Plan {
    std::vector<Entry> load, rejected;
    bool hasManifests{};
};

// Includes orphaned or unreadable manifests. A failed scan also disables hot reload.
bool HasManifests(const std::filesystem::path& directory);

// The same ID for initial discovery and hot reload. Pass the leaf name with
// its .asi extension. Invalid names produce an empty string.
std::string LegacyId(std::wstring_view fileName);

// Names are the file names from the host's nonrecursive ASI listing. The plan
// never opens executable code. Callers still handle failures during initialization.
Plan BuildPlan(const std::filesystem::path& directory, const std::vector<std::wstring>& names,
               const Host& host);

}  // namespace shvi::plugins
