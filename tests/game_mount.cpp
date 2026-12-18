// No title image or game calls. Synthetic IDs are confined to the test backend.
#include "core/game_mount.h"
#include "core/game_mount_session.h"
#include "core/mount_service.h"
#include <windows.h>
#include <fstream>
#include <thread>
#include <stdexcept>
#include <unordered_set>
#include <vector>

using namespace shvi;
using namespace shvi::game_mount;
namespace fs = std::filesystem;
namespace vr = vise_vfs;
static int checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) throw std::runtime_error("line " + std::to_string(__LINE__) + ": " #x); } while(0)

struct MemoryBackend final : vr::IStreamBackend {
    std::unordered_set<std::string> seen;
    bool available = false, refuse = false, collision = false;
    uint32_t calls = 0;
    uint16_t bind_raw_file(const char* path, vr::StreamAssetMeta& meta) override {
        std::ifstream input(fs::path(std::u8string_view(reinterpret_cast<const char8_t*>(path))),std::ios::binary);
        if (!input || input.peek()==EOF || !seen.insert(path).second) return vr::kInvalidRawEntryIndex;
        const auto id = static_cast<uint32_t>(seen.size());
        meta = {1,id,200ull+id,true};
        return static_cast<uint16_t>(id);
    }
    bool find_existing_slot(uint32_t, uint32_t, uint64_t, uint32_t& index, uint32_t&) override {
        index = collision ? 0 : vr::kInvalidLocalSlot;
        return available;
    }
    bool call_register_streaming_file(uint32_t h,uint32_t& out) override {
        ++calls;
        out = h + 100;
        return !refuse;
    }
    bool query_collection_asset(uint32_t,vr::StreamAssetMeta&) override { throw std::logic_error("unexpected lookup"); }
    bool is_loaded(uint32_t) override { throw std::logic_error("unexpected replacement"); }
    void replace_object_handle(uint32_t,uint32_t,bool) override { throw std::logic_error("unexpected replacement"); }
};


static void Exercise(unsigned expectedPlatforms, unsigned expectedStreams) {
    auto* catalog = mount::Api();
    Session s;
    CHECK(s.Index(catalog));
    const auto platforms = s.Status().platform_count;
    const auto streams = s.Status().stream_count;
    CHECK(platforms==expectedPlatforms && streams==expectedStreams && (streams || platforms));
    shvi_mount_summary_v1 published{};
    CHECK(catalog->summary(&published)==SHVI_OK && !published.scan_status);
    CHECK(mount::SourcePath(published.generation+1,0).empty());
    CHECK(mount::SourcePath(published.generation,published.file_count).empty());
    CHECK(s.Status().state == SHVI_GAME_MOUNT_WAITING);
    CHECK(s.Status().platform_hits == 0 && s.Status().stream_registered == 0);
    std::vector<std::pair<std::string,std::string>> requests;
    std::string local;
    CHECK(!s.files.resolve("platform:/not-in-receipt.zmt",local));
    for (unsigned i = 0; i < platforms; ++i) {
        shvi_mount_info_v1 e{};
        CHECK(catalog->entry(i,&e)==SHVI_OK);
        const std::string key = "PLATFORM:/" + std::string(e.path+9);
        CHECK(s.files.resolve(key,local));
        CHECK(local==mount::SourcePath(e.generation,i));
        CHECK(fs::file_size(fs::path(std::u8string(local.begin(),local.end()))) == e.bytes);
        requests.emplace_back(key,local);
    }
    CHECK(s.Status().platform_hits == 0);
    auto play = [&](size_t i) {
        auto& p = requests[i];
        Session::Redirected(p.first.c_str(),p.second.c_str(),&s);
    };
    std::vector<std::thread> readers;
    for (unsigned i=0;i<8;++i)
        readers.emplace_back([&] { if (platforms > 1) for (unsigned j=0;j<100;++j) play(j%(platforms-1)); });
    for (auto& t : readers) t.join();
    CHECK(s.Status().platform_hits == (platforms ? platforms-1:0));
    MemoryBackend mock;
    vr::StreamRouter router(&s.assets,&mock);
    auto first = router.sync_pending();
    CHECK(first.bound_now==streams && !first.addons_registered && mock.seen.size()==streams);
    s.Synced(first);
    CHECK(!s.Status().stream_registered && s.Status().state == SHVI_GAME_MOUNT_WAITING);
    mock.available = true;
    s.Synced(router.sync_pending());
    CHECK(s.Status().stream_registered == streams && s.Status().state ==
          (platforms ? SHVI_GAME_MOUNT_WAITING:SHVI_GAME_MOUNT_READY));
    s.Synced(router.sync_pending());
    CHECK(mock.calls==streams);
    if (platforms) play(platforms-1);
    auto result = s.Status();
    CHECK(result.state == SHVI_GAME_MOUNT_READY && result.platform_hits==platforms &&
          result.stream_registered==streams && !result.failures && !std::strcmp(result.title_id,published.title_id));
    s.Fail("simulated guard latch");
    CHECK(s.Status().state==SHVI_GAME_MOUNT_FAILED && !s.files.enabled() && !s.assets.enabled());
    if (platforms) CHECK(!s.files.resolve(requests[0].first,local));
    if (streams) {
        Session rejected;
        CHECK(rejected.Index(catalog));
        MemoryBackend bad;
        bad.available = bad.refuse = true;
        vr::StreamRouter failure(&rejected.assets,&bad);
        rejected.Synced(failure.sync_pending());
        CHECK(rejected.Failed() && rejected.Status().failures);
        Session conflict;
        CHECK(conflict.Index(catalog));
        MemoryBackend existing;
        existing.available = existing.collision = true;
        vr::StreamRouter stock(&conflict.assets,&existing);
        CHECK(stock.bind_pending() == streams);
        uint32_t index = 0;
        CHECK(stock.on_register_streaming_file(0x10004u,index) && index==0x10004u+100);
        conflict.Synced(stock.sync_pending());
        CHECK(conflict.Failed() && existing.calls==1);
    }
    Session wrong;
    CHECK(wrong.Index(catalog));
    Session::Redirected("platform:/unknown","unexpected-target",&wrong);
    CHECK(wrong.Failed());
    std::printf("PASS mock backend: platform=%u/%u streams=%u/%u title=%s\n",
                result.platform_hits,platforms,result.stream_registered,streams,result.title_id);
}

static void ForeignOwnerTest() {
    const auto root=fs::current_path()/("gm-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64()));
    CHECK(fs::create_directories(root/L"plugins"));
    CHECK(fs::create_directory(root/L"assets"));
    std::ofstream(root/L"plugins"/L"vise-vfs.asi").close();
    CHECK(game_mount::Start(root.wstring(),profiles::scarlett.build,1)==SHVI_E_UNSUPPORTED);
    Summary failure{};
    CHECK(game_mount::Api()->summary(&failure)==SHVI_OK && failure.state==SHVI_GAME_MOUNT_FAILED);
    CHECK(!failure.platform_hits && !failure.stream_registered && failure.failures);
    for (int i=0;i<8;++i)
        CHECK(game_mount::Start(root.wstring(),profiles::scarlett.build,1)==SHVI_E_NOT_READY);
    game_mount::Tick(true);
    CHECK(game_mount::Api()->summary(&failure)==SHVI_OK && failure.state==SHVI_GAME_MOUNT_FAILED);
}

int wmain(int argc,wchar_t** argv) try {
    const auto* api=game_mount::Api();
    Summary info{};
    CHECK(api && api->size==16 && api->abi_major==1);
    CHECK(api->summary(nullptr)==SHVI_E_INVALID_ARG);
    CHECK(api->summary(&info)==SHVI_OK && info.size==256 && info.state==SHVI_GAME_MOUNT_OFF);
    CHECK(!StreamAsset("stream/../other.zdd"));
    CHECK(!StreamAsset("stream/body.dll"));
    CHECK(!StreamAsset("stream/body.zdd.exe"));
    CHECK(PlatformTable("platform/other/data/camera.zmt"));
    CHECK(StreamAsset("stream/example+hi.zdd"));
    if (argc==1) {
        CHECK(!game_mount::Start(fs::current_path().wstring(),profiles::scarlett.build,0));
        CHECK(api->summary(&info)==SHVI_OK && info.state==SHVI_GAME_MOUNT_OFF);
        ForeignOwnerTest();
    } else {
        CHECK(argc==4);
        const auto root = fs::absolute(argv[1]).lexically_normal();
        CHECK(mount::StartAssets(root.wstring(),profiles::scarlett.build)==SHVI_OK);
        Exercise(static_cast<unsigned>(std::stoul(argv[2])),static_cast<unsigned>(std::stoul(argv[3])));
        CHECK(api->summary(&info)==SHVI_OK && info.state==SHVI_GAME_MOUNT_OFF);
        mount::Stop();
    }
    std::printf("PASS %d checks, offline only. No game session.\n",checks);
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr,"FAIL %s\n",e.what());
    return 1;
}
