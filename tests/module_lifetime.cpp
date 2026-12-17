// Include the implementation so the test can exercise its private snapshot
// guard without adding any DLL exports or linking a second copy of the code.
#include "core/title_finder.cpp"
#include <cstdio>
#include <filesystem>

using namespace shvi::title;

int wmain(int argc, wchar_t** argv) {
    if (argc != 2 || !std::filesystem::path(argv[1]).is_absolute()) return 2;
    constexpr unsigned cycles = 100;
    for (unsigned cycle = 1; cycle <= cycles; ++cycle) {
        const auto fail = [cycle](const char* message) {
            std::fprintf(stderr, "Cycle %u: %s\n", cycle, message);
            return 1;
        };
        HMODULE sample = LoadLibraryExW(argv[1], nullptr,
            LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!sample) return fail("Could not load the test DLL");
        {
            ModuleRef live(sample);
            if (live.handle != sample) return fail("Snapshot did not reference the sample");
            if (!FreeLibrary(sample)) return fail("Could not release the caller's reference");
            // The snapshot now owns the only reference.
            const auto base = reinterpret_cast<std::uintptr_t>(sample);
            std::uint32_t size = 0;
            char pdb[520]{};
            if (!ReadLoadedImage(base, &size, pdb, sizeof(pdb)) || !size)
                return fail("Snapshot lost its reference during image inspection");
            bool found = false;
            for (const auto& image : LoadedImages())
                if (image.base == base && image.sizeOfImage == size) found = true;
            if (!found) return fail("Module is absent from the live snapshot");
        }
        if (GetModuleHandleW(argv[1])) return fail("Snapshot leaked a module reference");
        ModuleRef gone(sample);
        if (gone.handle) return fail("A stale module address was accepted");
    }
    std::printf("PASS: %u module snapshot, unload and stale-address cycles\n", cycles);
    return 0;
}
