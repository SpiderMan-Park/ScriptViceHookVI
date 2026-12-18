#pragma once

#include "log.h"
#include "game_mount_policy.h"
#include "mount_service.h"
#include <shvi/game_mount.h>
#include <shvi/mount.h>
#include <stream_index.hpp>
#include <vfs_index.hpp>
#include <vector>
#include <atomic>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>

namespace shvi::game_mount {

using Summary = shvi_game_mount_summary_v1;
static_assert(sizeof(Summary) == 256 && sizeof(shvi_game_mount_v1) == 16);

// Session lifetime is the lifetime of the pinned Larp installation. No index
// mutation or file discovery after admission. Callbacks can arrive on multiple
// game threads. Never hold the observation lock across a backend call.
class Session {
    struct Redirect {
        std::string key, target;
        bool seen = false;
    };
    std::vector<Redirect> paths;
    mutable std::mutex lock;
    Summary report{sizeof(Summary), SHVI_GAME_MOUNT_OFF};
    std::atomic<bool> terminal{false};

    void Publish() noexcept {
        if (report.state == SHVI_GAME_MOUNT_WAITING &&
            report.platform_hits == report.platform_count && report.stream_registered == report.stream_count &&
            !report.failures) {
            report.state = SHVI_GAME_MOUNT_READY;
            strcpy_s(report.detail, "Observed all platform redirects and add-on registrations.");
            SHVI_LOG("game_mount READY title=%s platform=%u/%u registered=%u/%u failures=0",
                     report.title_id,report.platform_hits,report.platform_count,report.stream_registered,report.stream_count);
        }
    }
public:
    vise_vfs::VfsIndex files;
    vise_vfs::StreamIndex assets{true};

    Summary Status() const noexcept {
        std::lock_guard guard(lock);
        return report;
    }
    bool Failed() const noexcept { return terminal.load(std::memory_order_acquire); }
    void Fail(const char* reason) noexcept {
        std::lock_guard guard(lock);
        if (report.state == SHVI_GAME_MOUNT_FAILED) return;
        report.state = SHVI_GAME_MOUNT_FAILED;
        report.failures = 1;
        strncpy_s(report.detail, reason, _TRUNCATE);
        terminal.store(true, std::memory_order_release);
        files.set_enabled(false);
        assets.set_enabled(false);
        SHVI_LOG("game_mount FAILED platform=%u/%u registered=%u/%u reason=%s",
                 report.platform_hits, report.platform_count, report.stream_registered, report.stream_count, report.detail);
    }
    bool Index(const shvi_mount_v1* catalog) {
        shvi_mount_summary_v1 stage{};
        if (!catalog || catalog->summary(&stage) != SHVI_OK || !Admissible(stage)) return false;
        const auto platforms = stage.file_count - stage.stream_count;
        const auto streams = stage.stream_count;
        paths.reserve(platforms);
        for (uint32_t i = 0; i < stage.file_count; ++i) {
            shvi_mount_info_v1 entry{};
            if (catalog->entry(i,&entry) != SHVI_OK || entry.generation != stage.generation || !entry.owners)
                return false;
            const std::string path(entry.path);
            const auto local = mount::SourcePath(stage.generation,i);
            if (local.empty()) return false;
            if (PlatformTable(path)) {
                const std::string key = "platform:" + path.substr(8);
                if (!files.insert_override(key,local)) return false;
                paths.push_back({key,local});
            } else if (StreamAsset(path)) {
                const auto dot = path.rfind('.');
                if (dot == path.npos || dot <= 7 ||
                    !assets.add_entry(local,path.substr(7,dot-7),path.substr(dot+1),entry.bytes)) return false;
            } else return false;
        }
        if (paths.size()!=platforms || files.size()!=platforms || assets.size()!=streams) return false;
        std::lock_guard guard(lock);
        if (report.state != SHVI_GAME_MOUNT_OFF) return false;
        report.state = SHVI_GAME_MOUNT_WAITING;
        report.game_build = stage.game_build;
        report.platform_count = platforms;
        report.stream_count = streams;
        strcpy_s(report.title_id,stage.title_id);
        strcpy_s(report.detail,"Waiting for game redirects and stream registration.");
        SHVI_LOG("game_mount WAITING title=%s platform=0/%u registered=0/%u",stage.title_id,platforms,streams);
        return true;
    }
    static void Redirected(const char* request, const char* local, void* user) noexcept {
        auto& self = *static_cast<Session*>(user);
        if (self.Failed()) return;
        try {
            std::string key;
            if (request && local && vise_vfs::normalize_vfs_path(request,key)) {
                std::lock_guard guard(self.lock);
                if (self.report.state != SHVI_GAME_MOUNT_WAITING) return;
                for (auto& path : self.paths) {
                    if (path.key != key || path.target != local) continue;
                    if (path.seen) return;
                    path.seen = true;
                    ++self.report.platform_hits;
                    SHVI_LOG("game_mount redirect %u/%u %s",self.report.platform_hits,self.report.platform_count,request);
                    self.Publish();
                    return;
                }
            }
            self.Fail("Unexpected platform redirect.");
        } catch (...) { self.Fail("Could not record platform request."); }
    }
    // Take state from the engine-facing index after a title-thread sync.
    // Raw file binding, repeated callbacks and replacements do not count.
    void Synced(const vise_vfs::StreamSyncSummary& sync) noexcept {
        const auto counts = assets.state_counts();
        if (sync.failures || sync.skipped_loaded || sync.late_replacements || counts.failed ||
            counts.total != Status().stream_count || counts.replaced_late || counts.skipped_loaded ||
            counts.intercepted_at_mount) {
            Fail("Stream error or collision with an existing asset.");
            return;
        }
        std::lock_guard guard(lock);
        if (report.state != SHVI_GAME_MOUNT_WAITING) return;
        report.stream_registered = static_cast<uint32_t>(counts.registered_addon);
        SHVI_LOG("game_mount sync registered=%u/%u pending=%zu bound=%zu platform=%u/%u",
                 report.stream_registered,report.stream_count,counts.pending,counts.bound_to_raw,
                 report.platform_hits,report.platform_count);
        Publish();
    }
};
}
