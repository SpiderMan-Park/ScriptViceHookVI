// MIT, copyright (c) 2026 letilav0. License: VISE.txt
// Plate API from VISE v0.9.1, plugins/vise-menu/src/scarlett_runtime.cpp.
// Keep only native plate operations. No component cache updates, generic
// writes, module discovery, additional loader or independent thread.
namespace plate_data {
constexpr size_t kMaxPlateTextLen=8;
constexpr uintptr_t kRvaVehicleResolve       = 0x00D35050u;
constexpr uintptr_t kRvaVehicleVisualC16     = 0x04EC8C40u;
constexpr uintptr_t kRvaGetPlateData         = 0x0037D880u;
constexpr uintptr_t kRvaSetPlateText         = 0x038A34C0u;
constexpr uintptr_t kRvaGetPlateText         = 0x012941F0u;
constexpr uintptr_t kRvaApplyPlateShader     = 0x03D3B2B0u;
constexpr uintptr_t kMaxUserAddress = 0x00007FFFFFFEFFFFull;
constexpr DWORD kReadProtectMask =
    PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
    PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;

bool is_canonical_user_ptr(uintptr_t addr) noexcept {
    return addr >= 0x10000u && addr <= kMaxUserAddress;
}

bool is_readable_region(uintptr_t addr, size_t bytes) noexcept {
    if (!is_canonical_user_ptr(addr) || bytes == 0u) {
        return false;
    }
    if (addr > std::numeric_limits<uintptr_t>::max() - bytes ||
        (addr + bytes) > (kMaxUserAddress + 1u)) {
        return false;
    }
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(reinterpret_cast<const void*>(addr), &mbi, sizeof(mbi))) {
        return false;
    }
    if (mbi.State != MEM_COMMIT) {
        return false;
    }
    if ((mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0u ||
        (mbi.Protect & kReadProtectMask) == 0u) {
        return false;
    }
    const uintptr_t region_end = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
    return (addr + bytes) <= region_end;
}
bool safe_read_bytes(uintptr_t addr, void* dst, size_t len) noexcept {
    if (!is_readable_region(addr, len)) {
        return false;
    }
#if defined(_MSC_VER)
    __try {
        std::memcpy(dst, reinterpret_cast<const void*>(addr), len);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
#else
    std::memcpy(dst, reinterpret_cast<const void*>(addr), len);
    return true;
#endif
}

template <typename T>
bool safe_read(uintptr_t addr, T& out) noexcept {
    return safe_read_bytes(addr, &out, sizeof(T));
}
bool seh_read_vehicle_plate_text(uintptr_t base,
                                 shvi_entity_ref vehicle, uintptr_t expected,
                                 char out_buf[9]) noexcept {
    std::memset(out_buf, 0, 9u);
    alignas(16) shvi_entity_ref veh_copy = vehicle;
#if defined(_MSC_VER)
    __try {
#endif
        const auto resolve_veh =
            reinterpret_cast<uintptr_t (*)(const shvi_entity_ref*)>(base + kRvaVehicleResolve);
        const auto get_c16 =
            reinterpret_cast<uintptr_t (*)(uint32_t)>(base + kRvaVehicleVisualC16);
        const auto get_plate_data =
            reinterpret_cast<uintptr_t (*)(void*)>(base + kRvaGetPlateData);
        const auto get_plate_text =
            reinterpret_cast<const char* (*)(void*)>(base + kRvaGetPlateText);

        const uintptr_t veh_ptr = resolve_veh(&veh_copy);
        uint32_t ecs_handle = 0u;
        if (veh_ptr == 0u || veh_ptr != expected || !safe_read(veh_ptr + 0x9Cu, ecs_handle) ||
            ecs_handle == 0u) {
            return false;
        }
        const uintptr_t c16 = get_c16(ecs_handle);
        uintptr_t tagged_owner = 0u;
        if (c16 == 0u || !safe_read(c16 + 0x08u, tagged_owner) ||
            tagged_owner == 0u) {
            return false;
        }
        const uintptr_t plate_data = get_plate_data(reinterpret_cast<void*>(tagged_owner));
        if (plate_data == 0u || !is_readable_region(plate_data, 0x90u)) {
            return false;
        }
        const char* decoded = get_plate_text(reinterpret_cast<void*>(plate_data));
        if (decoded == nullptr ||
            !is_readable_region(reinterpret_cast<uintptr_t>(decoded), 8u)) {
            return false;
        }
        for (size_t i = 0u; i < kMaxPlateTextLen; ++i) {
            const char c = decoded[i];
            if (c == '\0') {
                break;
            }
            out_buf[i] = c;
        }
        out_buf[kMaxPlateTextLen] = '\0';
        return true;
#if defined(_MSC_VER)
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        std::memset(out_buf, 0, 9u);
        return false;
    }
#endif
}

bool seh_set_vehicle_plate_text(uintptr_t base,
                                shvi_entity_ref vehicle, uintptr_t expected,
                                const char* sanitized_text,
                                char out_decoded[9]) noexcept {
    std::memset(out_decoded, 0, 9u);
    alignas(16) shvi_entity_ref veh_copy = vehicle;
#if defined(_MSC_VER)
    __try {
#endif
        const auto resolve_veh =
            reinterpret_cast<uintptr_t (*)(const shvi_entity_ref*)>(base + kRvaVehicleResolve);
        const auto get_c16 =
            reinterpret_cast<uintptr_t (*)(uint32_t)>(base + kRvaVehicleVisualC16);
        const auto get_plate_data =
            reinterpret_cast<uintptr_t (*)(void*)>(base + kRvaGetPlateData);
        const auto set_plate_text =
            reinterpret_cast<int (*)(void*, const char*, int, int)>(base + kRvaSetPlateText);
        const auto apply_plate_shader =
            reinterpret_cast<void (*)(void*, void*)>(base + kRvaApplyPlateShader);
        const auto get_plate_text =
            reinterpret_cast<const char* (*)(void*)>(base + kRvaGetPlateText);

        const uintptr_t veh_ptr = resolve_veh(&veh_copy);
        uint32_t ecs_handle = 0u;
        if (veh_ptr == 0u || veh_ptr != expected || !safe_read(veh_ptr + 0x9Cu, ecs_handle) || ecs_handle == 0u) {
            return false;
        }
        const uintptr_t c16 = get_c16(ecs_handle);
        uintptr_t tagged_owner = 0u;
        if (c16 == 0u || !safe_read(c16 + 0x08u, tagged_owner) || tagged_owner == 0u) {
            return false;
        }
        const uintptr_t plate_data = get_plate_data(reinterpret_cast<void*>(tagged_owner));
        if (plate_data == 0u || !is_readable_region(plate_data, 0x90u)) {
            return false;
        }

        // Encode ASCII -> font glyphs (centered in 8 chars) and upload to vehicle plate shaders.
        (void)set_plate_text(reinterpret_cast<void*>(plate_data), sanitized_text, 0,
                             static_cast<int>(kMaxPlateTextLen));
        apply_plate_shader(reinterpret_cast<void*>(tagged_owner), reinterpret_cast<void*>(plate_data));

        // The caller owns persistence. Decode the value returned by the game.
        const char* decoded = get_plate_text(reinterpret_cast<void*>(plate_data));
        if (decoded != nullptr && is_readable_region(reinterpret_cast<uintptr_t>(decoded), 8u)) {
            std::memcpy(out_decoded, decoded, kMaxPlateTextLen);
            out_decoded[kMaxPlateTextLen] = '\0';
        }
        return true;
#if defined(_MSC_VER)
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        std::memset(out_decoded, 0, 9u);
        return false;
    }
#endif
}
std::string sanitize_plate_text(std::string_view raw) {
    std::string filtered;
    filtered.reserve(std::min(raw.size(), kMaxPlateTextLen));

    for (unsigned char ch : raw) {
        if (ch >= 'a' && ch <= 'z') {
            ch = static_cast<unsigned char>(ch - ('a' - 'A'));
        }
        const bool is_alpha = (ch >= 'A' && ch <= 'Z');
        const bool is_digit = (ch >= '0' && ch <= '9');
        const bool is_space = (ch == ' ');
        if (!is_alpha && !is_digit && !is_space) {
            continue;
        }
        if (is_space && filtered.empty()) {
            continue;
        }
        filtered.push_back(static_cast<char>(ch));
        if (filtered.size() >= kMaxPlateTextLen) {
            break;
        }
    }

    while (!filtered.empty() && filtered.back() == ' ') {
        filtered.pop_back();
    }
    return filtered;
}
}
