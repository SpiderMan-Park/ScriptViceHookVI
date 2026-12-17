// Read a small prefix without loading a large asset into memory.
#include <shvi/mount.h>
#include <shvi/services.h>
#include <cstdio>

extern "C" SHVI_PLUGIN_EXPORT int shvi_plugin_load(const shvi_api* api) {
    if (!shvi_api_compatible(api)) return SHVI_E_ABI_MISMATCH;
    const auto* mount=static_cast<const shvi_mount_v1*>(
        shvi_find_service(SHVI_MOUNT_SERVICE,SHVI_MOUNT_ABI_MAJOR));
    if (!mount || mount->size<sizeof(*mount)) return SHVI_E_UNSUPPORTED;
    shvi_mount_summary_v1 stage{};
    shvi_mount_info_v1 first{};
    if (mount->summary(&stage) || stage.scan_status || !stage.file_count ||
        mount->entry(0,&first) || first.generation!=stage.generation) return SHVI_E_NOT_READY;
    unsigned char prefix[64]{};
    uint32_t count{};
    if (mount->read(first.path,stage.generation,0,prefix,sizeof(prefix),&count) || !count)
        return SHVI_E_FAILED;
    char line[512]{};
    std::snprintf(line,sizeof(line),"MountReader: %u files, %u streams. Read %u bytes from %s (SHA-256 %s).",
                  stage.file_count,stage.stream_count,count,first.path,first.sha256);
    api->log(line);
    return SHVI_OK;
}
