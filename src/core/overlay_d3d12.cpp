// Modified for the single-file offline Larp build, 2026-12-17.
// GENERIC. D3D12 overlay. See overlay_d3d12.h for the contract.
#include "overlay_d3d12.h"
#include "canvas_polygon.h"
#include "canvas_mask.h"
#include "canvas_mask_packet.h"

#include "log.h"
#include "frame_timing.h"
#include "image_metadata.h"
#include "vise_hud.h"
#include "shvi/shvi.h"

#include <MinHook.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <dxgi1_6.h>
#include <imgui.h>
#include <imgui_impl_dx12.h>
#include <objbase.h>
#include <wincodec.h>
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <climits>
#include <deque>
#include <memory>
#include <cmath>
#include <cstring>
#include <iterator>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace shvi::overlay {
namespace {

template <class T>
void SafeRelease(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

// ------------------------------------------------------------------ hooked signatures
using PresentPfn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using Present1Pfn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
using ResizeBuffersPfn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
using ResizeBuffers1Pfn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain3*, UINT, UINT, UINT, DXGI_FORMAT, UINT,
                                                      const UINT*, IUnknown* const*);
using CreateSwapChainPfn = HRESULT(STDMETHODCALLTYPE*)(IDXGIFactory*, IUnknown*, DXGI_SWAP_CHAIN_DESC*,
                                                       IDXGISwapChain**);
using CreateForHwndPfn = HRESULT(STDMETHODCALLTYPE*)(IDXGIFactory2*, IUnknown*, HWND, const DXGI_SWAP_CHAIN_DESC1*,
                                                     const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*, IDXGIOutput*,
                                                     IDXGISwapChain1**);
using CreateForCoreWindowPfn = HRESULT(STDMETHODCALLTYPE*)(IDXGIFactory2*, IUnknown*, IUnknown*,
                                                           const DXGI_SWAP_CHAIN_DESC1*, IDXGIOutput*,
                                                           IDXGISwapChain1**);
using CreateForCompositionPfn = HRESULT(STDMETHODCALLTYPE*)(IDXGIFactory2*, IUnknown*, const DXGI_SWAP_CHAIN_DESC1*,
                                                            IDXGIOutput*, IDXGISwapChain1**);
using ExecutePfn = void(STDMETHODCALLTYPE*)(ID3D12CommandQueue*, UINT, ID3D12CommandList* const*);

// ------------------------------------------------------------------ state
// Only Present owns GPU resources. A buffer holds the SRV together with
// its immutable texture until the queue completes its signal.
struct HudTexture {
    ID3D12Resource* resource{};
    bool* occupied{};
    std::size_t* charged{};
    std::size_t bytes{};
    UINT64 handle{};
    ~HudTexture(){
        SafeRelease(resource);
        if(occupied)*occupied=false;
        if(charged)*charged-=bytes;
    }
};
using HudUploads=vise_hud::Uploads<HudTexture>;
struct BufferState {
    ID3D12CommandAllocator* alloc = nullptr;
    UINT64 fenceValue = 0;
    std::vector<ID3D12Resource*> atlasUploads;
    HudUploads::Batch hudImages;
    Microsoft::WRL::ComPtr<ID3D12Resource> maskBuffer;
    UINT64 maskCapacity=0;
    void retireAtlas() {
        for (auto* upload : atlasUploads) if (upload) upload->Release();
        atlasUploads.clear();
        hudImages.clear();
    }
};

// The SRV heap: slots [0, kSrvDescriptors) for ImGui (its font atlas) and the FP16 offscreen target, then
// kTextureSlots for plugin images, so images can never starve ImGui of descriptors.
constexpr UINT kSrvDescriptors = 64;
constexpr UINT kSrvHeapSize = kSrvDescriptors + kTextureSlots;
constexpr UINT kNoSlot = UINT_MAX;
std::atomic<bool> motionAvailable{false};
std::atomic<std::uint64_t> lastPresentMs{};
detail::DrawSizeState publishedSize;
std::atomic<bool> warmLighting{};
constexpr std::size_t kDecodesPerFrame = 2;  // GPU upload budget; no file decode on Present

// Keep the DLL resident for the lifetime of an asynchronous decode or
// pipeline build. No worker waits on a frame or ever uses the swap chain.
using OverlayJob=void(*)(void*);
struct OverlayWork {
    HMODULE module{};
    OverlayJob fn{};
    void* data{};
};
void CALLBACK RunOverlayWork(PTP_CALLBACK_INSTANCE instance,void* arg){
    std::unique_ptr<OverlayWork> job(static_cast<OverlayWork*>(arg));
    FreeLibraryWhenCallbackReturns(instance,job->module);
    try{job->fn(job->data);}catch(...){}
}
bool SubmitOverlayWork(OverlayJob fn,void* data){
    auto* work=new(std::nothrow) OverlayWork{nullptr,fn,data};
    if(!work)return false;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
          reinterpret_cast<LPCWSTR>(&RunOverlayWork),&work->module)){delete work;return false;}
    if(TrySubmitThreadpoolCallback(&RunOverlayWork,work,nullptr))return true;
    FreeLibrary(work->module);
    delete work;
    return false;
}
struct Lighting;
struct MaskRenderer;
// The one swap chain the overlay draws on, and everything it built for it.
struct Chain {
    IDXGISwapChain* sc = nullptr;  // identity only: no reference held
    ID3D12Device* device = nullptr;
    ID3D12CommandQueue* queue = nullptr;
    QueueSource source = QueueSource::None;

    // per-buffer state, rebuilt after a resize
    bool built = false;
    UINT width = 0, height = 0, bufferCount = 0;
    DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
    bool texSlotUsed[kTextureSlots] = {};  // slot i is heap index kSrvDescriptors + i
    std::size_t hudBytes{};
    HudUploads hudUploads;
    std::vector<BufferState> buffers;
    ID3D12DescriptorHeap* rtvHeap = nullptr;
    UINT rtvSize = 0;
    ID3D12GraphicsCommandList* list = nullptr;

    // lives as long as the device
    ID3D12Fence* fence = nullptr;
    UINT64 fenceLast = 0;
    UINT64 skippedBusy = 0;
    bool fenceFault = false;
    HANDLE event = nullptr;

    // Dear ImGui
    ImGuiContext* imgui = nullptr;
    ImFont* fonts[draw::kFontCount] = {};  // regular, bold, display; null falls back to the regular face
    ImFont* semiBold{};
    ID3D12DescriptorHeap* srvHeap = nullptr;
    UINT srvSize = 0;
    bool srvUsed[kSrvDescriptors] = {};
    bool backendInit = false;
    DXGI_FORMAT backendFormat = DXGI_FORMAT_UNKNOWN;
    UINT backendFrames = 0;
    DXGI_FORMAT formatLogged = DXGI_FORMAT_UNKNOWN;

    // FP16 (scRGB) swap chains: ImGui draws into an 8-bit offscreen target, a composite
    // pass blends it over the back buffer in linear light. The target is per-size state.
    ID3D12Resource* offscreen = nullptr;
    ID3D12DescriptorHeap* offscreenRtvHeap = nullptr;
    D3D12_CPU_DESCRIPTOR_HANDLE offscreenSrvCpu{};
    D3D12_GPU_DESCRIPTOR_HANDLE offscreenSrvGpu{};
    bool offscreenSrv = false;
    ID3D12RootSignature* compositeRoot = nullptr;  // built once
    ID3D12PipelineState* compositePso = nullptr;
    // Lazily allocated only for a frame requesting scene motion. The
    // direct queue serializes read/write of the one pre-HUD scene copy.
    ID3D12Resource* motionScene = nullptr;
    ID3D12RootSignature* motionRoot = nullptr;
    ID3D12PipelineState* motionPso = nullptr;
    D3D12_GPU_DESCRIPTOR_HANDLE motionGpu{};
    UINT motionSlot = kNoSlot;
    std::shared_ptr<Lighting> lighting;
    std::shared_ptr<MaskRenderer> masks;
    UINT lightingSlot=kNoSlot;
    bool allowLighting=false;
};

struct HudBinding {
    shvi_vise_hud_fn fn;
    void* user;
    std::uintptr_t id;
};

struct Global {
    std::recursive_mutex mu;  // present / resize / status / callbacks
    draw::DrawList* list = nullptr;

    PresentPfn origPresent = nullptr;
    Present1Pfn origPresent1 = nullptr;
    ResizeBuffersPfn origResizeBuffers = nullptr;
    ResizeBuffers1Pfn origResizeBuffers1 = nullptr;
    CreateSwapChainPfn origCreateSwapChain = nullptr;
    CreateForHwndPfn origCreateForHwnd = nullptr;
    CreateForCoreWindowPfn origCreateForCoreWindow = nullptr;
    CreateForCompositionPfn origCreateForComposition = nullptr;
    ExecutePfn origExecute = nullptr;

    std::mutex mapMu;  // swap chain -> queue, from the creation hooks (AddRef'd queues)
    std::unordered_map<void*, ID3D12CommandQueue*> queues;

    bool haveChain = false;
    Chain chain;
    bool loggedOther = false;
    int unmatchedPresents = 0;  // late attach: presents with no queue found
    int othersSinceOurs = 0;    // presents of other swap chains since ours last presented
    bool fallbackGaveUp = false;
    std::atomic<bool> disabled{false};
    std::uint64_t frames = 0;
    std::vector<std::pair<PresentFn, void*>> callbacks;
    std::vector<HudBinding> hud;
    vise_hud::Images hudImages;
    std::uintptr_t hudSequence = 0;
    bool testPattern = false;
    std::atomic<bool> enabled{true};  // SetEnabled: false = pass straight through
    bool faultNextFrame = false;  // testing::FaultNextFrame
    // Stale-frame cut-off: the generation the present thread last saw and when it changed.
    std::uint64_t seenGeneration = 0;
    ULONGLONG generationSeenAt = 0;
};
Global* G = nullptr;

// Textures (TextureAdd). The registry is filled from any thread; the GPU side (res, slot) is only touched
// on the present thread, under G->mu and then Tex().mu (never the other way round).
enum class TexState { Pending, Ready, Failed };
struct Animation {
    canvas_math::Layout tiles{};
    std::vector<UINT> ends; // strictly increasing frame ends in milliseconds
    UINT plays=1;
    ULONGLONG start=0; // written on Present only, on the first automatic draw
};
struct TexEntry {
    std::wstring path;
    void* owner = nullptr;
    TexState state = TexState::Pending;
    std::shared_ptr<const std::vector<std::uint8_t>> pixels;
    std::shared_ptr<Animation> animation;
    bool decoding=false;
    std::uint64_t revision{};
    image_metadata::Size header{};
    bool startup=false;
    bool preload=false;
    ULONGLONG touched=0;
    ID3D12Resource* res = nullptr;
    UINT slot = kNoSlot;  // texture slot, see kSrvHeapSize
    UINT width = 0, height = 0;
};
// GPU memory a frame in flight may still read: released once the fence passes `after`.
struct Retired {
    ID3D12Resource* res = nullptr;
    UINT slot = kNoSlot;
    UINT64 after = 0;
    bool stamped = false;  // false: freed off the present thread; stamped with the last submitted frame there
};
struct TextureStore {
    std::mutex mu;
    std::uint32_t nextId = 1;  // never reused: a stale id finds nothing
    std::unordered_map<std::uint32_t, TexEntry> map;
    std::vector<Retired> retired;
    std::vector<std::uint32_t> startupImages;
    std::deque<std::uint32_t> preloadImages;
    std::deque<std::uint32_t> decodeQueue;
    bool decoding=false;
};
TextureStore& Tex() {
    static auto* s = new TextureStore;  // never destroyed: a present may run during process exit
    return *s;
}

thread_local int t_depth = 0;  // >0 inside a hooked DXGI call: nested hooked calls pass straight through
// Late attach: the last DIRECT queue that executed on this thread since its last present
// (no reference: it is used, and cleared, by the present that follows on the same thread).
thread_local ID3D12CommandQueue* t_lastDirect = nullptr;
constexpr int kFallbackPresents = 120;
constexpr int kTakeoverPresents = 60;  // ~1 s at 60 fps with the attached swap chain silent

// ------------------------------------------------------------------ SEH
using StepFn = void (*)(void*);

int CaptureFault(EXCEPTION_POINTERS* ep, DWORD* code, void** addr) {
    *code = ep->ExceptionRecord->ExceptionCode;
    *addr = ep->ExceptionRecord->ExceptionAddress;
    return EXCEPTION_EXECUTE_HANDLER;
}

// No C++ objects here: __try cannot unwind them. Callers hold their locks outside.
bool SehRun(StepFn fn, void* arg, DWORD* code, void** addr) {
    __try {
        fn(arg);
        return true;
    } __except (CaptureFault(GetExceptionInformation(), code, addr)) {
        return false;
    }
}

std::string ModuleRva(const void* addr) {
    HMODULE m = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            static_cast<LPCWSTR>(addr), &m) || !m) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%p", addr);
        return buf;
    }
    char path[MAX_PATH] = {};
    GetModuleFileNameA(m, path, MAX_PATH);
    const char* base = std::strrchr(path, '\\');
    base = base ? base + 1 : path;
    char buf[MAX_PATH + 32];
    std::snprintf(buf, sizeof(buf), "%s+0x%llX", base,
                  static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(addr) -
                                                  reinterpret_cast<std::uintptr_t>(m)));
    return buf;
}

// ------------------------------------------------------------------ helpers
D3D12_RESOURCE_BARRIER Transition(ID3D12Resource* r, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to) {
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = r;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = from;
    b.Transition.StateAfter = to;
    return b;
}

// A failed signal leaves submitted work with no trustworthy completion
// point. Keep its resources alive; never guess that a reset is safe.
bool FreezeGpu(Chain& c, const char* stage, HRESULT hr = E_FAIL) {
    publishedSize.clear();
    c.fenceFault = true;
    G->disabled = true;
    motionAvailable.store(false, std::memory_order_relaxed);
    SHVI_LOG("overlay: %s failed hr=0x%08lX submitted=%llu; overlay off, GPU resources retained",
             stage, static_cast<unsigned long>(hr), c.fenceLast);
    return false;
}

// Only for resize/rebuild. Normal presents never wait for the overlay.
bool WaitAll(Chain& c) {
    if (c.fenceFault) return false;
    if (!c.fenceLast) return true;
    if (!c.fence || !c.event) return FreezeGpu(c, "missing fence");
    const UINT64 done = c.fence->GetCompletedValue();
    if (done == UINT64_MAX) return FreezeGpu(c, "device removed", c.device->GetDeviceRemovedReason());
    if (done >= c.fenceLast) return true;
    const auto t = timing::active() ? timing::stamp() : 0;
    const HRESULT hr = c.fence->SetEventOnCompletion(c.fenceLast, c.event);
    if (FAILED(hr)) return FreezeGpu(c, "fence event", hr);
    const DWORD result = WaitForSingleObject(c.event, 180);
    const UINT64 after = c.fence->GetCompletedValue();
    if (t) SHVI_LOG("[perf fence] t=%llu us=%llu status=%lu done=%llu target=%llu",
                    t, timing::stamp()-t, result, after, c.fenceLast);
    if (result != WAIT_OBJECT_0 || after == UINT64_MAX || after < c.fenceLast)
        return FreezeGpu(c, "resize completion", result == WAIT_TIMEOUT ? DXGI_ERROR_WAIT_TIMEOUT : E_FAIL);
    return true;
}

// Per-buffer state only (and the FP16 offscreen target); ImGui, the fence, the
// composite pipeline and the device stay.
void ReleaseBuffers(Chain& c) {
    publishedSize.clear();
    motionAvailable.store(false,std::memory_order_relaxed);
    c.lighting.reset();
    c.masks.reset();
    if(c.lightingSlot<kSrvDescriptors)c.srvUsed[c.lightingSlot]=false;
    c.lightingSlot=kNoSlot;
    c.allowLighting=false;
    SafeRelease(c.motionScene);
    SafeRelease(c.motionPso);
    SafeRelease(c.motionRoot);
    if(c.motionSlot<kSrvDescriptors)c.srvUsed[c.motionSlot]=false;
    c.motionSlot=kNoSlot;c.motionGpu={};
    for (auto& b : c.buffers) { b.retireAtlas(); SafeRelease(b.alloc); }
    c.buffers.clear();
    c.hudUploads.cache.clear();
    SafeRelease(c.rtvHeap);
    SafeRelease(c.list);
    SafeRelease(c.offscreen);
    SafeRelease(c.offscreenRtvHeap);
    if (c.offscreenSrv) {
        SIZE_T i = (c.offscreenSrvCpu.ptr - c.srvHeap->GetCPUDescriptorHandleForHeapStart().ptr) / c.srvSize;
        if (i < kSrvDescriptors) c.srvUsed[i] = false;
        c.offscreenSrv = false;
    }
    c.built = false;
}

void SrvAlloc(ImGui_ImplDX12_InitInfo* info, D3D12_CPU_DESCRIPTOR_HANDLE* cpu, D3D12_GPU_DESCRIPTOR_HANDLE* gpu) {
    auto* c = static_cast<Chain*>(info->UserData);
    for (UINT i = 0; i < kSrvDescriptors; ++i) {
        if (c->srvUsed[i]) continue;
        c->srvUsed[i] = true;
        *cpu = c->srvHeap->GetCPUDescriptorHandleForHeapStart();
        *gpu = c->srvHeap->GetGPUDescriptorHandleForHeapStart();
        cpu->ptr += SIZE_T(i) * c->srvSize;
        gpu->ptr += UINT64(i) * c->srvSize;
        return;
    }
    // Out of descriptors: hand out slot 0 again (wrong texture, never a crash).
    *cpu = c->srvHeap->GetCPUDescriptorHandleForHeapStart();
    *gpu = c->srvHeap->GetGPUDescriptorHandleForHeapStart();
}

void SrvFree(ImGui_ImplDX12_InitInfo* info, D3D12_CPU_DESCRIPTOR_HANDLE cpu, D3D12_GPU_DESCRIPTOR_HANDLE) {
    auto* c = static_cast<Chain*>(info->UserData);
    SIZE_T i = (cpu.ptr - c->srvHeap->GetCPUDescriptorHandleForHeapStart().ptr) / c->srvSize;
    if (i < kSrvDescriptors) c->srvUsed[i] = false;
}

// ------------------------------------------------------------------ textures (present thread)
std::string Utf8(const std::wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string s(n > 0 ? n - 1 : 0, '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), n, nullptr, nullptr);
    return s;
}

D3D12_CPU_DESCRIPTOR_HANDLE TexCpu(const Chain& c, UINT slot) {
    D3D12_CPU_DESCRIPTOR_HANDLE h = c.srvHeap->GetCPUDescriptorHandleForHeapStart();
    h.ptr += SIZE_T(kSrvDescriptors + slot) * c.srvSize;
    return h;
}
D3D12_GPU_DESCRIPTOR_HANDLE TexGpu(const Chain& c, UINT slot) {
    D3D12_GPU_DESCRIPTOR_HANDLE h = c.srvHeap->GetGPUDescriptorHandleForHeapStart();
    h.ptr += UINT64(kSrvDescriptors + slot) * c.srvSize;
    return h;
}

#include "canvas_gif.inc"

// Straight-alpha RGBA8 pixels, including fully composited GIF frames.
// Called from bootstrap or the background worker. Never from Present.
bool DecodeImage(const std::wstring& path, std::vector<std::uint8_t>* px, UINT* w, UINT* h, std::string* why,
                 std::shared_ptr<Animation>* animation,
                 size_t byteLimit = size_t(kMaxTextureSide)*kMaxTextureSide*4) {
    const HRESULT ci = CoInitializeEx(nullptr, COINIT_MULTITHREADED);  // RPC_E_CHANGED_MODE: an STA, also fine
    IWICImagingFactory* wic = nullptr;
    IWICBitmapDecoder* dec = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* conv = nullptr;
    bool ok = false;
    try { do {
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) {
            *why = "WIC not available";
            break;
        }
        if (FAILED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand,
                                                  &dec)) ||
            FAILED(dec->GetFrame(0, &frame))) {
            *why = "not an image WIC can read";
            break;
        }
        GUID format{};
        UINT count{};
        if(SUCCEEDED(dec->GetContainerFormat(&format))&&IsEqualGUID(format,GUID_ContainerFormatGif)&&
           SUCCEEDED(dec->GetFrameCount(&count))&&count>1){
            ok=DecodeGif(wic,dec,count,*px,*w,*h,*animation,byteLimit);
            if(!ok)*why="invalid or oversized GIF";
            break;
        }
        UINT fw = 0, fh = 0;
        frame->GetSize(&fw, &fh);
        if (!fw || !fh || fw > kMaxTextureSide || fh > kMaxTextureSide) {
            *why = std::to_string(fw) + "x" + std::to_string(fh) + " (at most " + std::to_string(kMaxTextureSide) +
                   " a side)";
            break;
        }
        if (size_t(fw)*fh*4 > byteLimit) break;  // leave oversized files on the normal loading path
        if (FAILED(wic->CreateFormatConverter(&conv)) ||
            FAILED(conv->Initialize(frame, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0,
                                    WICBitmapPaletteTypeCustom))) {
            *why = "no conversion to RGBA";
            break;
        }
        px->resize(std::size_t(fw) * fh * 4);
        if (FAILED(conv->CopyPixels(nullptr, fw * 4, static_cast<UINT>(px->size()), px->data()))) {
            *why = "decoding failed";
            break;
        }
        *w = fw, *h = fh;
        ok = true;
    } while (false); } catch(...) {ok=false;}
    SafeRelease(conv);
    SafeRelease(frame);
    SafeRelease(dec);
    SafeRelease(wic);
    if (SUCCEEDED(ci)) CoUninitialize();
    return ok;
}

// One bounded queue for dynamic requests. Read and convert outside both
// locks. A release or owner unload invalidates the single-use texture ID.
void DecodeWorker(void*){
    auto& t=Tex();
    for(;;){
        std::wstring path;
        std::uint32_t id{};
        std::uint64_t revision{};
        {
            std::lock_guard lock(t.mu);
            if(t.decodeQueue.empty()){t.decoding=false;return;}
            id=t.decodeQueue.front();t.decodeQueue.pop_front();
            const auto found=t.map.find(id);
            if(found==t.map.end())continue;
            revision=found->second.revision;
            try{path=found->second.path;}catch(...){found->second.decoding=false;continue;}
        }
        UINT w{},h{};
        std::shared_ptr<Animation> animation;
        std::shared_ptr<std::vector<std::uint8_t>> px;
        std::string why;
        bool ok=false;
        try{
            px=std::make_shared<std::vector<std::uint8_t>>();
            ok=DecodeImage(path,px.get(),&w,&h,&why,&animation);
        }catch(...){}
        if(!ok)SHVI_LOG("overlay: image %u decode failed: %s",id,why.c_str());
        std::vector<std::shared_ptr<const std::vector<std::uint8_t>>> evicted;
        {
            std::lock_guard lock(t.mu);
            const auto found=t.map.find(id);
            if(found==t.map.end())continue;
            auto& e=found->second;
            if(e.revision!=revision)continue;
            e.decoding=false;
            if(e.state!=TexState::Pending||e.pixels||e.path!=path)continue;
            if(!ok){e.state=TexState::Failed;continue;}
            // Dynamic file pixels are only staging. Bound both number and
            // bytes, never evict bootstrap pixels, editable images or a
            // transfer already selected by PrepareTextures.
            size_t bytes=px->size(),count=1;
            for(const auto& pair:t.map){
                const auto& item=pair.second;
                if(item.path.empty()||!item.pixels||item.startup)continue;
                bytes+=item.pixels->size();++count;
            }
            while(bytes>(128u<<20)||count>64){
                TexEntry* victim=nullptr;
                for(auto& pair:t.map){
                    auto& item=pair.second;
                    if(item.path.empty()||!item.pixels||item.startup||item.pixels.use_count()!=1||
                       item.state!=TexState::Pending)continue;
                    if(!victim||item.touched<victim->touched)victim=&item;
                }
                if(!victim)break;
                bytes-=victim->pixels->size();--count;
                try{evicted.push_back(std::move(victim->pixels));}catch(...){break;}
                victim->animation.reset();
                victim->width=victim->height=0;
            }
            if(bytes>(128u<<20)||count>64)continue;
            e.width=w;e.height=h;e.pixels=px;e.animation=std::move(animation);
            if(e.preload&&t.preloadImages.size()<64){
                try{t.preloadImages.push_back(id);}catch(...){}
            }
        }
    }
}
// Only called by the script/bootstrap producer, never the drawing thread.
// A failed post leaves the image eligible for retry.
bool QueueDecode(TextureStore& t,std::uint32_t id,TexEntry& e){
    if(e.state!=TexState::Pending||e.path.empty())return false;
    e.touched=GetTickCount64();
    if(e.pixels||e.decoding||t.decodeQueue.size()>=64)return false;
    try{t.decodeQueue.push_back(id);}catch(...){return false;}
    e.decoding=true;
    return !std::exchange(t.decoding,true);
}
void StartDecoding(TextureStore& t){
    if(SubmitOverlayWork(&DecodeWorker,nullptr))return;
    std::lock_guard lock(t.mu);
    for(auto id:t.decodeQueue){
        const auto e=t.map.find(id);
        if(e!=t.map.end())e->second.decoding=false;
    }
    t.decodeQueue.clear();
    t.decoding=false;
}

// A texture with px in it, copied on the overlay's open command list (before ImGui draws). *upload is the
// staging buffer that copy reads: it must outlive this frame on the GPU.
bool UploadTexture(Chain& c, const std::vector<std::uint8_t>& px, UINT w, UINT h, UINT slot, ID3D12Resource** tex,
                   ID3D12Resource** upload) {
    D3D12_HEAP_PROPERTIES dh{D3D12_HEAP_TYPE_DEFAULT};
    D3D12_RESOURCE_DESC td{};
    td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    td.Width = w;
    td.Height = h;
    td.DepthOrArraySize = 1;
    td.MipLevels = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    if (FAILED(c.device->CreateCommittedResource(&dh, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_COPY_DEST,
                                                 nullptr, IID_PPV_ARGS(tex))))
        return false;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{};
    UINT64 total = 0;
    c.device->GetCopyableFootprints(&td, 0, 1, 0, &fp, nullptr, nullptr, &total);
    D3D12_HEAP_PROPERTIES uh{D3D12_HEAP_TYPE_UPLOAD};
    D3D12_RESOURCE_DESC bd{};
    bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    bd.Width = total;
    bd.Height = 1;
    bd.DepthOrArraySize = 1;
    bd.MipLevels = 1;
    bd.SampleDesc.Count = 1;
    bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    void* mem = nullptr;
    if (FAILED(c.device->CreateCommittedResource(&uh, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_GENERIC_READ,
                                                 nullptr, IID_PPV_ARGS(upload))) ||
        FAILED((*upload)->Map(0, nullptr, &mem))) {
        SafeRelease(*upload);
        SafeRelease(*tex);
        return false;
    }
    for (UINT y = 0; y < h; ++y)
        std::memcpy(static_cast<std::uint8_t*>(mem) + fp.Offset + std::size_t(y) * fp.Footprint.RowPitch,
                    px.data() + std::size_t(y) * w * 4, std::size_t(w) * 4);
    (*upload)->Unmap(0, nullptr);
    D3D12_TEXTURE_COPY_LOCATION dst{*tex, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX};
    dst.SubresourceIndex = 0;
    D3D12_TEXTURE_COPY_LOCATION src{*upload, D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT};
    src.PlacedFootprint = fp;
    c.list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    auto toSrv = Transition(*tex, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    c.list->ResourceBarrier(1, &toSrv);
    c.device->CreateShaderResourceView(*tex, nullptr, TexCpu(c, slot));
    return true;
}

UINT TexSlotAlloc(Chain& c) {
    for (UINT i = 0; i < kTextureSlots; ++i)
        if (!c.texSlotUsed[i]) {
            c.texSlotUsed[i] = true;
            return i;
        }
    return kNoSlot;
}

void FreeRetired(Chain& c, Retired& r) {
    SafeRelease(r.res);
    if (r.slot < kTextureSlots) c.texSlotUsed[r.slot] = false;
    r.slot = kNoSlot;
}

// The device is idle (WaitAll ran) and its heap is about to go: drop every texture's GPU side. They decode
// again on the next device.
void DropTextureGpu(Chain& c) {
    std::vector<Retired> drop;
    {
        TextureStore& t = Tex();
        std::lock_guard<std::mutex> lock(t.mu);
        for (auto& [id, e] : t.map) {
            if (e.res || e.slot != kNoSlot) drop.push_back({e.res, e.slot, 0, true});
            e.res = nullptr;
            e.slot = kNoSlot;
            if (e.state == TexState::Ready) e.state = TexState::Pending;
        }
        drop.insert(drop.end(), t.retired.begin(), t.retired.end());
        t.retired.clear();
    }
    for (Retired& r : drop) FreeRetired(c, r);
    std::memset(c.texSlotUsed, 0, sizeof(c.texSlotUsed));
}

struct TexView {
    D3D12_GPU_DESCRIPTOR_HANDLE gpu;
    UINT width, height;
    std::shared_ptr<Animation> animation;
};
using TexViews = std::unordered_map<std::uint32_t, TexView>;

// Before ImGui draws (the list is open): releases what finished frames no longer read, then makes every
// image the frame draws ready, uploading at most kDecodesPerFrame new ones. No D3D12 call runs under
// Tex().mu, so a fault in one can't leave the lock held for a game thread's texture_load.
void PrepareTextures(Chain& c, const draw::Frame* frame, TexViews* views, UINT64 done) {
    struct Want {
        std::uint32_t id;
        std::wstring path;
        std::shared_ptr<const std::vector<std::uint8_t>> pixels;
        UINT width,height;
        bool prefetch=false;
    };
    std::vector<Retired> finished;
    std::vector<Want> decode;
    TextureStore& t = Tex();
    {
        std::lock_guard<std::mutex> lock(t.mu);
        for (std::size_t i = 0; i < t.retired.size();) {
            Retired& r = t.retired[i];
            if (!r.stamped) {  // freed since the last present: the frames submitted so far may read it
                r.after = c.fenceLast;
                r.stamped = true;
            }
            if (r.after <= done) {
                finished.push_back(r);
                t.retired[i] = t.retired.back();
                t.retired.pop_back();
            } else {
                ++i;
            }
        }
        if (frame) {
            for (const draw::Item& it : *frame) {
                if ((it.kind != draw::Item::Kind::Image&&it.kind!=draw::Item::Kind::ImageAdd)||
                    views->count(it.texture)) continue;
                auto e = t.map.find(it.texture);
                if (e == t.map.end()) continue;
                if (e->second.state == TexState::Ready) {
                    views->emplace(it.texture, TexView{TexGpu(c, e->second.slot), e->second.width, e->second.height,
                                                      e->second.animation});
                } else if (e->second.state == TexState::Pending && e->second.pixels && decode.size() < kDecodesPerFrame &&
                           std::none_of(decode.begin(), decode.end(), [&](const Want& w) { return w.id == it.texture; })) {
                    decode.push_back({it.texture,e->second.path,e->second.pixels,e->second.width,e->second.height});
                }
            }
        }
        // During loading, spread the startup atlas transfers across Presents.
        // Requested images always win. IDs are single-use, and an optional
        // upload that fails stays Pending for normal on-demand creation.
        while (decode.empty() && (!t.startupImages.empty()||!t.preloadImages.empty())) {
            const bool bootstrap=!t.startupImages.empty();
            const auto id=bootstrap?t.startupImages.back():t.preloadImages.front();
            if(bootstrap)t.startupImages.pop_back();
            else t.preloadImages.pop_front();
            const auto it=t.map.find(id);
            if (it==t.map.end()) continue;
            const auto& e=it->second;
            if (e.state==TexState::Pending && e.pixels && !e.path.empty())
                decode.push_back({id,e.path,e.pixels,e.width,e.height,true});
        }
    }
    for (Retired& r : finished) FreeRetired(c, r);

    for (const Want& want : decode) {
        const UINT w=want.width,h=want.height;
        std::string why;
        ID3D12Resource* tex = nullptr;
        ID3D12Resource* upload = nullptr;
        UINT slot = kNoSlot;
        const auto startImage=timing::active()?timing::stamp():0;
        bool ok = bool(want.pixels);
        if (ok && (slot = TexSlotAlloc(c)) == kNoSlot) {
            ok = false;
            why = "all " + std::to_string(kTextureSlots) + " image slots in use";
        }
        if (ok && !UploadTexture(c, *want.pixels, w, h, slot, &tex, &upload)) {
            ok = false;
            why = "creating the GPU texture failed";
        }
        if(startImage && !want.path.empty()) SHVI_LOG("[perf texture] upload=%u warm=%d ok=%d us=%llu prefetch=%d",
            want.id,int(bool(want.pixels)),int(ok),static_cast<unsigned long long>(timing::stamp()-startImage),
            int(want.prefetch));
        if (!ok && slot != kNoSlot) c.texSlotUsed[slot] = false;
        std::shared_ptr<Animation> animation;
        bool freed = false;
        {
            std::lock_guard<std::mutex> lock(t.mu);
            if (upload) t.retired.push_back({upload, kNoSlot, c.fenceLast + 1, true});  // read by this frame's copy
            auto e = t.map.find(want.id);
            if (e == t.map.end() || want.pixels!=e->second.pixels) {  // removed or updated during upload
                freed = true;
                if (tex) t.retired.push_back({tex, slot, c.fenceLast + 1, true});
            } else if (ok) {
                e->second.res = tex;
                e->second.slot = slot;
                e->second.width = w;
                e->second.height = h;
                animation=e->second.animation;
                e->second.state = TexState::Ready;
            } else if (!want.prefetch) {
                e->second.state = TexState::Failed;
            }
            if(!freed&&!e->second.startup&&!e->second.path.empty()&&(ok||!want.prefetch))
                e->second.pixels.reset(); // upload resource already owns a copy
        }
        if (ok && !freed && !want.prefetch) views->emplace(want.id, TexView{TexGpu(c, slot), w, h,animation});
        if (!ok && !want.prefetch) SHVI_LOG("overlay: image %u (%s) not drawn: %s", want.id, Utf8(want.path).c_str(), why.c_str());
    }
}

// How the overlay draws on a format. Rtv: ImGui straight into the back buffer.
// Composite: ImGui into an 8-bit offscreen target, blended over the back buffer in
// linear light (scRGB: sRGB -> linear, x kScRgbWhite).
enum class FormatPath { Rtv, Composite, Skip };

// 200 nits paper white / 80 nits (scRGB 1.0).
constexpr float kScRgbWhite = 2.5f;

FormatPath PathFor(DXGI_FORMAT f) {
    switch (f) {
        case DXGI_FORMAT_R8G8B8A8_UNORM:
        case DXGI_FORMAT_B8G8R8A8_UNORM:
        case DXGI_FORMAT_R10G10B10A2_UNORM:  // SDR values written unchanged (dim under HDR10), logged once
            return FormatPath::Rtv;
        case DXGI_FORMAT_R16G16B16A16_FLOAT:
            return FormatPath::Composite;
        default:
            return FormatPath::Skip;
    }
}

// Fullscreen triangle; the offscreen target holds premultiplied sRGB-encoded colour
// (ImGui's alpha blend onto transparent black). Un-premultiply, decode, scale, re-premultiply.
constexpr char kCompositeHlsl[] = R"(
Texture2D t0 : register(t0);
SamplerState s0 : register(s0);
struct V { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
V vs(uint id : SV_VertexID) {
    V o;
    o.uv = float2((id << 1) & 2, id & 2);
    o.pos = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}
float3 ToLinear(float3 c) {
    return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}
float4 ps(V i) : SV_Target {
    float4 c = t0.Sample(s0, i.uv);
    if (c.a <= 0.0) return float4(0, 0, 0, 0);
    float3 lin = ToLinear(saturate(c.rgb / c.a)) * WHITE;
    return float4(lin * c.a, c.a);
}
)";

bool BuildCompositePipeline(Chain& c) {
    if (c.compositePso) return true;
    D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0};
    D3D12_ROOT_PARAMETER param{};
    param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    param.DescriptorTable.NumDescriptorRanges = 1;
    param.DescriptorTable.pDescriptorRanges = &range;
    param.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_STATIC_SAMPLER_DESC sampler{};
    sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.MaxLOD = D3D12_FLOAT32_MAX;
    sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC rd{1, &param, 1, &sampler, D3D12_ROOT_SIGNATURE_FLAG_NONE};
    ID3DBlob* blob = nullptr;
    ID3DBlob* errors = nullptr;
    HRESULT hr = D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors);
    SafeRelease(errors);
    if (FAILED(hr)) return false;
    hr = c.device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(),
                                       IID_PPV_ARGS(&c.compositeRoot));
    SafeRelease(blob);
    if (FAILED(hr)) return false;

    char white[32];
    std::snprintf(white, sizeof(white), "%.4f", kScRgbWhite);
    const D3D_SHADER_MACRO defines[] = {{"WHITE", white}, {nullptr, nullptr}};
    ID3DBlob* vs = nullptr;
    ID3DBlob* ps = nullptr;
    bool ok = SUCCEEDED(D3DCompile(kCompositeHlsl, sizeof(kCompositeHlsl) - 1, nullptr, defines, nullptr, "vs",
                                   "vs_5_0", 0, 0, &vs, nullptr)) &&
              SUCCEEDED(D3DCompile(kCompositeHlsl, sizeof(kCompositeHlsl) - 1, nullptr, defines, nullptr, "ps",
                                   "ps_5_0", 0, 0, &ps, &errors));
    if (errors) {
        SHVI_LOG("overlay: composite shader: %s", static_cast<const char*>(errors->GetBufferPointer()));
        SafeRelease(errors);
    }
    if (ok) {
        D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
        pd.pRootSignature = c.compositeRoot;
        pd.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
        pd.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
        auto& bl = pd.BlendState.RenderTarget[0];
        bl.BlendEnable = TRUE;
        bl.SrcBlend = D3D12_BLEND_ONE;
        bl.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
        bl.BlendOp = D3D12_BLEND_OP_ADD;
        bl.SrcBlendAlpha = D3D12_BLEND_ONE;
        bl.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
        bl.BlendOpAlpha = D3D12_BLEND_OP_ADD;
        bl.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        pd.SampleMask = UINT_MAX;
        pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        pd.RasterizerState.DepthClipEnable = TRUE;
        pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        pd.NumRenderTargets = 1;
        pd.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
        pd.SampleDesc.Count = 1;
        ok = SUCCEEDED(c.device->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&c.compositePso)));
    }
    SafeRelease(vs);
    SafeRelease(ps);
    return ok;
}

#include "motion_blur.inc"
#include "canvas_light.inc"
#include "canvas_mask.inc"

bool BuildOffscreen(Chain& c) {
    D3D12_HEAP_PROPERTIES hp{D3D12_HEAP_TYPE_DEFAULT};
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rd.Width = c.width;
    rd.Height = c.height;
    rd.DepthOrArraySize = 1;
    rd.MipLevels = 1;
    rd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    rd.SampleDesc.Count = 1;
    rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    D3D12_CLEAR_VALUE clear{DXGI_FORMAT_R8G8B8A8_UNORM, {0, 0, 0, 0}};
    if (FAILED(c.device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
                                                 D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &clear,
                                                 IID_PPV_ARGS(&c.offscreen))))
        return false;
    D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1};
    if (FAILED(c.device->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&c.offscreenRtvHeap)))) return false;
    c.device->CreateRenderTargetView(c.offscreen, nullptr, c.offscreenRtvHeap->GetCPUDescriptorHandleForHeapStart());
    ImGui_ImplDX12_InitInfo info;
    info.UserData = &c;
    SrvAlloc(&info, &c.offscreenSrvCpu, &c.offscreenSrvGpu);
    c.offscreenSrv = true;
    c.device->CreateShaderResourceView(c.offscreen, nullptr, c.offscreenSrvCpu);
    return true;
}

// Builds the per-buffer state (and, the first time, ImGui) for desc d.
// Menu faces from the system font folder: Segoe UI, Segoe UI Bold, Bahnschrift (a narrow display face for
// titles). A missing file falls back to the built-in vector font, so text always draws. The SDK's
// ui::TextWidth uses these faces' advance widths to fit labels into a panel.
void LoadFonts(Chain& c, ImGuiIO& io) {
    char dir[MAX_PATH] = {};
    UINT n = GetWindowsDirectoryA(dir, MAX_PATH);
    std::string fonts = (n > 0 && n < MAX_PATH) ? std::string(dir) + "\\Fonts\\" : std::string("C:\\Windows\\Fonts\\");
    static const char* const kFiles[draw::kFontCount] = {"segoeui.ttf", "segoeuib.ttf", "bahnschrift.ttf"};
    for (int i = 0; i <= draw::kFontCount; ++i) {
        const bool medium = i == draw::kFontCount;
        std::string path = fonts + (medium ? "seguisb.ttf" : kFiles[i]);
        if (GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
        ImFontConfig cfg;
        cfg.OversampleH = 2;
        auto& face = medium ? c.semiBold : c.fonts[i];
        face = io.Fonts->AddFontFromFileTTF(path.c_str(), 0.0f, &cfg);
        // Merge on-demand Chinese glyphs into every face. Keep the Latin metrics.
        if (face) {
            std::string chinese = fonts + (i == draw::kFontBold ? "msyhbd.ttc" : "msyh.ttc");
            if (GetFileAttributesA(chinese.c_str()) != INVALID_FILE_ATTRIBUTES) {
                ImFontConfig zh;
                zh.MergeMode = true;
                zh.OversampleH = 1;
                zh.FontNo = 0;
                io.Fonts->AddFontFromFileTTF(chinese.c_str(), 0.0f, &zh);
            }
        }
    }
    if (!c.fonts[draw::kFontRegular]) c.fonts[draw::kFontRegular] = io.Fonts->AddFontDefaultVector();
    SHVI_LOG("overlay: fonts %s / %s / %s", c.fonts[0] ? "regular" : "-", c.fonts[1] ? "bold" : "-", c.fonts[2] ? "display" : "-");
}

bool Build(Chain& c, const DXGI_SWAP_CHAIN_DESC1& d) {
    c.width = d.Width;
    c.height = d.Height;
    c.format = d.Format;
    c.bufferCount = d.BufferCount;
    if (!c.fence) {
        if (FAILED(c.device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&c.fence)))) return false;
        c.event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!c.event) return false;
    }
    D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, d.BufferCount};
    if (FAILED(c.device->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&c.rtvHeap)))) return false;
    c.rtvSize = c.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    c.buffers.resize(d.BufferCount);
    for (auto& b : c.buffers) {
        if (FAILED(c.device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&b.alloc))))
            return false;
        b.fenceValue = 0;
    }
    if (FAILED(c.device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, c.buffers[0].alloc, nullptr,
                                           IID_PPV_ARGS(&c.list))))
        return false;
    if (FAILED(c.list->Close())) return false;

    if (!c.imgui) {
        ImGuiContext* prev = ImGui::GetCurrentContext();
        c.imgui = ImGui::CreateContext();
        ImGui::SetCurrentContext(c.imgui);
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        LoadFonts(c, io);
        ImGui::SetCurrentContext(prev);
    }
    if (!c.srvHeap) {
        D3D12_DESCRIPTOR_HEAP_DESC sd{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, kSrvHeapSize,
                                      D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE};
        if (FAILED(c.device->CreateDescriptorHeap(&sd, IID_PPV_ARGS(&c.srvHeap)))) return false;
        c.srvSize = c.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    }
    const bool composite = PathFor(d.Format) == FormatPath::Composite;
    if (composite && (!BuildCompositePipeline(c) || !BuildOffscreen(c))) return false;
    DXGI_FORMAT rtvFormat = composite ? DXGI_FORMAT_R8G8B8A8_UNORM : d.Format;
    ImGui::SetCurrentContext(c.imgui);
    if (c.backendInit && (c.backendFormat != rtvFormat || c.backendFrames != d.BufferCount)) {
        ImGui_ImplDX12_Shutdown();  // the GPU is idle: WaitAll ran before the rebuild
        c.backendInit = false;
    }
    if (!c.backendInit) {
        ImGui_ImplDX12_InitInfo info;
        info.Device = c.device;
        info.CommandQueue = c.queue;
        info.NumFramesInFlight = static_cast<int>(d.BufferCount);
        info.RTVFormat = rtvFormat;
        info.DSVFormat = DXGI_FORMAT_UNKNOWN;
        info.UserData = &c;
        info.SrvDescriptorHeap = c.srvHeap;
        info.SrvDescriptorAllocFn = &SrvAlloc;
        info.SrvDescriptorFreeFn = &SrvFree;
        if (!ImGui_ImplDX12_Init(&info)) return false;
        c.backendInit = true;
        c.backendFormat = rtvFormat;
        c.backendFrames = d.BufferCount;
    }
    c.built = true;
    c.allowLighting=d.SampleDesc.Count==1&&!d.Stereo&&
        !(d.Flags&(DXGI_SWAP_CHAIN_FLAG_HW_PROTECTED|DXGI_SWAP_CHAIN_FLAG_RESTRICTED_CONTENT))&&
        UINT64(d.Width)*d.Height<=(64u<<20)/4;
    motionAvailable.store(SupportsMotion(d),std::memory_order_relaxed);
    return true;
}

ImU32 Col(std::uint32_t rgba) {
    return IM_COL32((rgba >> 24) & 0xFF, (rgba >> 16) & 0xFF, (rgba >> 8) & 0xFF, rgba & 0xFF);
}

void Gradient(ImDrawList* dl,const draw::Item& it,float w,float h){
    const float x=it.x*w,y=it.y*h,dx=it.w*w,dy=it.h*h;
    if(!(dx>0&&dy>0))return;
    const float half=.5f*(std::min)(dx,dy);
    const float radius=(std::min)(half,it.scale*h);
    const float line=it.u0*h;
    const auto tint=[&](float u,float v,float coverage=1.f){
        auto channel=[&](unsigned bit){
            auto component=[&](std::uint32_t color){return float((color>>bit)&255u);};
            const auto a=(1-u)*component(it.rgba)+u*component(it.tr);
            const auto b=(1-u)*component(it.bl)+u*component(it.br);
            return unsigned(((1-v)*a+v*b)*(bit?1.f:coverage)+.5f);
        };
        return IM_COL32(channel(24),channel(16),channel(8),channel(0));
    };
    if(!line&&!radius){
        // Two-colour gradients are affine. For four independent corners use
        // a bounded grid to approximate a bilinear surface without a seam.
        const int n=(it.rgba==it.tr&&it.br==it.bl)||(it.rgba==it.bl&&it.tr==it.br)?1:8;
        for(int j=0;j<n;++j)for(int i=0;i<n;++i){
            const float u=float(i)/float(n),v=float(j)/float(n),s=float(i+1)/float(n),t=float(j+1)/float(n);
            dl->AddRectFilledMultiColor({x+dx*u,y+dy*v},{x+dx*s,y+dy*t},tint(u,v),tint(s,v),tint(s,t),tint(u,t));
        }
        return;
    }
    const auto start=dl->VtxBuffer.Size;
    if(line<=0||line>=half)dl->AddRectFilled({x,y},{x+dx,y+dy},IM_COL32_WHITE,radius);
    else{
        const float pad=.5f*line;
        dl->AddRect({x+pad,y+pad},{x+dx-pad,y+dy-pad},IM_COL32_WHITE,(std::max)(0.f,radius-pad),line);
    }
    for(int i=start;i<dl->VtxBuffer.Size;++i){
        auto& p=dl->VtxBuffer[i];
        p.col=tint(std::clamp((p.pos.x-x)/dx,0.f,1.f),std::clamp((p.pos.y-y)/dy,0.f,1.f),
                   float(p.col>>IM_COL32_A_SHIFT)/255.f);
    }
}
void DrawItems(Chain& c, BufferState& buffer, ImDrawList* dl, const draw::Frame& frame, const TexViews& views, float W, float H,
               ID3D12Resource* target,D3D12_CPU_DESCRIPTOR_HANDLE rtv,ULONGLONG now) {
    ImFont* fallback = c.fonts[draw::kFontRegular] ? c.fonts[draw::kFontRegular] : ImGui::GetFont();
    int clips=0;
    // Bound pathological self-intersecting input per frame. Never cut a
    // polygon in half or count an entire screen height as tessellation work.
    int polygonBudget=262144;
    MaskFrame masks;
    for (const draw::Item& it : frame) {
        ImFont* font = it.font >= 0 && it.font < draw::kFontCount && c.fonts[it.font] ? c.fonts[it.font] : fallback;
        ImU32 col = Col(it.rgba);
        using Kind=draw::Item::Kind;
        if(it.kind==Kind::MotionBlur)continue;
        if(it.kind==Kind::MaskPush||it.kind==Kind::MaskPop){
            masks.change(c,buffer,dl,frame,it,W,H);continue;
        }
        if(it.kind==Kind::ClipPush){
            dl->PushClipRect({it.x*W,it.y*H},{(it.x+it.w)*W,(it.y+it.h)*H},true);++clips;continue;
        }
        if(it.kind==Kind::ClipPop){if(clips>0){dl->PopClipRect();--clips;}continue;}
        if(masks.omit(it.kind))continue;
        if(it.kind==Kind::Gradient){Gradient(dl,it,W,H);continue;}
        if(it.kind==Kind::Line){
            dl->AddLine({it.x*W,it.y*H},{it.w*W,it.h*H},col,(std::max)(0.5f,it.scale*H));continue;
        }
        if(it.kind==Kind::Polygon){
            const int count=int(it.points.size()/2);
            if(count<3||count>canvas_polygon::limit||!(it.rgba&255u)||polygonBudget<count*count)continue;
            polygonBudget-=count*count;
            using XY=canvas_polygon::Point;
            auto pixel=[&](XY point){return ImVec2{point.x*W,point.y*H};};
            const auto saved=dl->Flags;
            canvas_polygon::fill(it.points.data(),count,[&](const XY* p,int size){
                ImVec2 points[canvas_polygon::limit];
                for(int i=0;i<size;++i)points[i]=pixel(p[i]);
                dl->AddConcavePolyFilled(points,size,col);
            },[&](XY a,XY b,XY d){
                dl->Flags&=~ImDrawFlags_AAFill;
                dl->AddTriangleFilled(pixel(a),pixel(b),pixel(d),col);
            });
            dl->Flags=saved;
            continue;
        }
        if (it.kind == draw::Item::Kind::Rect) {
            dl->AddRectFilled(ImVec2(it.x * W, it.y * H), ImVec2((it.x + it.w) * W, (it.y + it.h) * H), col);
            continue;
        }
        if (it.kind == Kind::Image||it.kind==Kind::ImageAdd) {
            if(it.kind==Kind::ImageAdd&&!c.lighting)PrepareLighting(c);
            auto v = views.find(it.texture);  // missing: freed, failed, or not decoded yet
            if (v == views.end() || !v->second.width) continue;
            UINT width=v->second.width,height=v->second.height;
            canvas_math::UV uv{it.u0,it.v0,it.u1,it.v1};
            if(auto* a=v->second.animation.get()){
                if(!a->start&&it.imageFrame<0)a->start=now;
                const auto n=canvas_math::frameAt(a->ends,a->plays,now-a->start,it.imageFrame);
                width/=a->tiles.columns;height/=a->tiles.rows;
                if(it.kind==Kind::ImageAdd){
                    const float x=float(n%a->tiles.columns),y=float(n/a->tiles.columns);
                    uv={x/float(a->tiles.columns),y/float(a->tiles.rows),
                        (x+1)/float(a->tiles.columns),(y+1)/float(a->tiles.rows)};
                }else uv=canvas_math::region(a->tiles,n,width,height,uv);
            }
            if(it.kind==Kind::ImageAdd){
                if(!clips)DrawLight(c,dl,target,rtv,v->second.gpu,it,uv,W,H);
                continue;
            }
            const float x0 = it.x * W, y0 = it.y * H, x1 = (it.x + it.w) * W;
            // h <= 0: as tall as the image's aspect ratio makes it at this width, in pixels.
            const float y1 = it.h > 0 ? (it.y + it.h) * H
                                      : y0 + (x1 - x0) * float(height) * (it.v1-it.v0)
                                          / (float(width)*(it.u1-it.u0));
            if(!std::isfinite(y1))continue;
            dl->AddImage(ImTextureRef(static_cast<ImTextureID>(v->second.gpu.ptr)), ImVec2(x0, y0), ImVec2(x1, y1),
                         ImVec2(uv.u0,uv.v0), ImVec2(uv.u1,uv.v1), col);
            continue;
        }
        float size = it.scale * H * kTextScale;
        if (!(size >= 1.0f) || it.text.empty()) continue;
        const char* b = it.text.data();
        const char* e = b + it.text.size();
        ImVec2 ts = font->CalcTextSizeA(size, FLT_MAX, 0.0f, b, e);
        float px = it.x * W;
        if (it.align == 1) px -= ts.x * 0.5f;
        else if (it.align == 2) px -= ts.x;
        dl->AddText(font, size, ImVec2(px, it.y * H), col, b, e);
    }
    masks.reset(dl);
    while(clips-->0)dl->PopClipRect();
}

// ------------------------------------------------------------------ the present step
// Everything the step acquires lives here, outside the SEH frame: after a fault OnPresent
// still releases the back buffer (a leaked reference would fail the host's ResizeBuffers).
struct FrameArgs {
    IDXGISwapChain* sc = nullptr;
    IDXGISwapChain3* sc3 = nullptr;
    ID3D12Resource* bb = nullptr;
    std::shared_ptr<const draw::Frame> frame;
    TexViews views;  // the frame's images, by texture id
};

struct CallbackArgs {
    PresentFn fn;
    void* user;
    const PresentContext* ctx;
};

void RunCallback(void* p) {
    auto* a = static_cast<CallbackArgs*>(p);
    a->fn(*a->ctx, a->user);
}

// Each callback under its own SEH guard: a fault unregisters that callback only.
void RunCallbacks(const PresentContext& ctx) {
    auto callbacks = G->callbacks;  // a callback may (un)register
    for (auto& [fn, user] : callbacks) {
        CallbackArgs a{fn, user, &ctx};
        DWORD code = 0;
        void* addr = nullptr;
        if (SehRun(&RunCallback, &a, &code, &addr)) continue;
        SHVI_LOG("overlay: present callback %s faulted (0x%08lX at %s); unregistered",
                 ModuleRva(reinterpret_cast<const void*>(fn)).c_str(), static_cast<unsigned long>(code),
                 ModuleRva(addr).c_str());
        UnregisterPresent(fn, user);
    }
}

// The host owns the draw list. A per-call cookie rejects a saved table on a
// later frame, in another callback, or on the wrong thread without dereferencing
// an untrusted context pointer. Never transfer the ImGui context to the guest.
struct HudSink {
    Chain& chain;
    BufferState& buffer;
    ImDrawList* list;
    ImFont* font;
    float baseSize;
    using Ink=vise_hud::Color;
    static ImU32 packed(Ink c){return ImGui::ColorConvertFloat4ToU32({c.r,c.g,c.b,c.a});}
    void push(float x,float y,float w,float h){list->PushClipRect({x,y},{x+w,y+h},true);}
    void pop(){list->PopClipRect();}
    void gradient(float x,float y,float w,float h,Ink first,Ink last,bool vertical){
        const auto a=packed(first),b=packed(last);
        list->AddRectFilledMultiColor({x,y},{x+w,y+h},a,vertical?a:b,b,vertical?b:a);
    }
    ImFont* face(int weight) const {
        auto* selected=weight==1?chain.semiBold:weight==2?chain.fonts[draw::kFontBold]:font;
        return selected?selected:font;
    }
    void measure(vise_str_view_t s,float px,int weight,float& w,float& h) const {
        const float size=std::max(px,1.f);
        const auto result=face(weight)->CalcTextSizeA(size,FLT_MAX,0,s.data,s.data+s.len);
        w=result.x*(px/size);h=result.y*(px/size);
    }
    void text(float x,float y,vise_str_view_t s,float px,int weight,Ink ink,int32_t align) const {
        if(align){
            float w{},h{};
            measure(s,px,weight,w,h);
            x-=align==1?w*.5f:w;
        }
        // ImGui rounds a baked font to whole pixels. Never request a zero
        // raster size, even for a caller using a fractional pixel height.
        const int first=list->VtxBuffer.Size;
        list->AddText(face(weight),std::max(px,1.f),{x,y},packed(ink),s.data,s.data+s.len);
        if(px<1.f)for(int i=first;i<list->VtxBuffer.Size;++i){
            auto& p=list->VtxBuffer[i].pos;
            p.x=x+(p.x-x)*px;p.y=y+(p.y-y)*px;
        }
    }
    std::shared_ptr<HudTexture> upload(const vise_hud::Picture& pic) {
        // Include aligned staging rows and conservative 64 KiB allocations.
        // Exhaustion refuses the draw, never evicts another frame's image.
        const size_t pitch=(size_t(pic.width)*4+255)&~size_t(255);
        const size_t bytes=2*((pitch*pic.height+65535)&~size_t(65535));
        if(chain.hudBytes+bytes>(size_t(256)<<20))return {};
        auto image=std::make_shared<HudTexture>();
        buffer.atlasUploads.push_back(nullptr);
        const UINT slot=TexSlotAlloc(chain);
        if(slot==kNoSlot){buffer.atlasUploads.pop_back();return {};}
        image->occupied=&chain.texSlotUsed[slot];
        image->handle=TexGpu(chain,slot).ptr;
        if(!image->handle || !UploadTexture(chain,*pic.bytes,pic.width,pic.height,slot,
                                           &image->resource,&buffer.atlasUploads.back())){
            buffer.atlasUploads.pop_back();
            return {};
        }
        image->charged=&chain.hudBytes;image->bytes=bytes;
        chain.hudBytes+=bytes;
        return image;
    }
    bool image(const vise_hud::Picture& pic,float x,float y,float w,float h,Ink tint) {
        const auto color=packed(tint);
        if(!(color&IM_COL32_A_MASK))return false;
        const auto* texture=chain.hudUploads.pin(pic,buffer.hudImages,
                                                [this](const auto& source){return upload(source);});
        if(!texture)return false;
        list->AddImage(ImTextureRef(static_cast<ImTextureID>(texture->handle)),{x,y},{x+w,y+h},
                       {0,0},{1,1},color);
        return true;
    }
};
using HudCanvas=vise_hud::Borrow<HudSink>;

HudCanvas* Canvas(void* token) {
    return HudCanvas::get(token);
}

bool HudCoord(float value) {
    return std::isfinite(value) && std::abs(value) <= 1048576.0f;
}

ImU32 HudColor(float r, float g, float b, float a) {
    if (!std::isfinite(r) || !std::isfinite(g) || !std::isfinite(b) || !std::isfinite(a) || a <= 0)
        return 0;
    return ImGui::ColorConvertFloat4ToU32({r, g, b, a});
}

void HudBox(void* token, float x, float y, float w, float h, ImU32 color, float rounding, float thickness) {
    auto* frame = Canvas(token);
    if (!frame || !(color & IM_COL32_A_MASK) || !HudCoord(x) || !HudCoord(y) ||
        !HudCoord(w) || !HudCoord(h) || w <= 0 || h <= 0 || !std::isfinite(rounding)) return;
    rounding = std::clamp(rounding, 0.0f, std::min(w, h) * 0.5f);
    if (thickness > 0)
        frame->out.list->AddRect({x, y}, {x + w, y + h}, color, rounding, thickness);
    else
        frame->out.list->AddRectFilled({x, y}, {x + w, y + h}, color, rounding);
}

void VISE_CALL HudRect(void* token, float x, float y, float w, float h, float r, float g, float b,
                       float a, float rounding) {
    HudBox(token, x, y, w, h, HudColor(r, g, b, a), rounding, 0);
}

void VISE_CALL HudOutline(void* token, float x, float y, float w, float h, float r, float g, float b,
                          float a, float rounding, float thickness) {
    if (thickness > 0 && thickness <= 512)
        HudBox(token, x, y, w, h, HudColor(r, g, b, a), rounding, thickness);
}

void VISE_CALL HudLine(void* token, float x1, float y1, float x2, float y2, float r, float g, float b,
                       float a, float thickness) {
    auto* frame = Canvas(token);
    if (!frame || !HudCoord(x1) || !HudCoord(y1) || !HudCoord(x2) || !HudCoord(y2) ||
        (x1 == x2 && y1 == y2) || !(thickness > 0 && thickness <= 512)) return;
    const auto color = HudColor(r, g, b, a);
    if (color & IM_COL32_A_MASK) frame->out.list->AddLine({x1, y1}, {x2, y2}, color, thickness);
}

float HudSize(HudCanvas& frame, vise_str_view_t text, float scale) {
    if (!text.data || !text.len || text.len > 4096 || text.len > frame.bytes) return 0;
    frame.bytes -= text.len;
    const float pixels = frame.out.baseSize * scale;
    if (!(pixels >= 1 && pixels <= 128) || std::memchr(text.data, '\0', text.len) ||
        !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data, static_cast<int>(text.len),
                             nullptr, 0)) return 0;
    return std::round(pixels);
}

void VISE_CALL HudText(void* token, float x, float y, vise_str_view_t text, float scale,
                       float r, float g, float b, float a, int32_t align) {
    auto* frame = Canvas(token);
    if (!frame || !HudCoord(x) || !HudCoord(y) || align < 0 || align > 2) return;
    const auto color = HudColor(r, g, b, a);
    if (!(color & IM_COL32_A_MASK)) return;
    const float size = HudSize(*frame, text, scale);
    if (size == 0) return;
    const char* end = text.data + text.len;
    if (align) {
        const float width = frame->out.font->CalcTextSizeA(size, FLT_MAX, 0, text.data, end).x;
        x -= align == 1 ? width * 0.5f : width;
    }
    frame->out.list->AddText(frame->out.font, size, {x, y}, color, text.data, end);
}

void VISE_CALL HudMeasure(void* token, vise_str_view_t text, float scale, float* width, float* height) {
    auto* frame = Canvas(token);
    const float size = frame ? HudSize(*frame, text, scale) : 0;
    ImVec2 result{};
    if (size > 0)
        result = frame->out.font->CalcTextSizeA(size, FLT_MAX, 0, text.data, text.data + text.len);
    if (width) *width = result.x;
    if (height) *height = result.y;
}

struct HudCall {
    HudBinding binding;
    shvi_vise_draw_ext_v1 api;
};

void CallHud(void* data) {
    const auto* call = static_cast<HudCall*>(data);
    call->binding.fn(call->binding.user, &call->api.base);
}

void RunHud(Chain& chain,BufferState& buffer,ImDrawList* list, ImVec2 viewport) {
    if (G->hud.empty()) return;
    // Overlay mutex held. Respect removals from earlier callbacks in the
    // snapshot. Registrations made during this frame start on the next one.
    const auto callbacks = G->hud;
    for (const auto& binding : callbacks) {
        auto current = [&](const HudBinding& item) { return binding.id == item.id; };
        if (!G->enabled || std::none_of(G->hud.begin(), G->hud.end(), current)) continue;
        if(G->hudSequence==UINTPTR_MAX)break;
        HudCanvas frame{{chain,buffer,list,ImGui::GetFont(),ImGui::GetFontSize()},
                        G->hudImages,binding.id,reinterpret_cast<void*>(++G->hudSequence)};
        HudCall call{binding,HudCanvas::api({sizeof(shvi_vise_draw_v1),frame.token,viewport.x,viewport.y,
                                             HudRect,HudOutline,HudLine,HudText,HudMeasure})};
        frame.table=&call.api.base;
        DWORD code = 0;
        void* address = nullptr;
        HudCanvas* previous = std::exchange(HudCanvas::current, &frame);
        const bool ok = SehRun(CallHud, &call, &code, &address);
        HudCanvas::current=previous;
        frame.finish();
        if (!ok) {
            G->hudImages.drop(binding.id);
            std::erase_if(G->hud, current);
            SHVI_LOG("overlay: HUD callback faulted (0x%08lX at %s), unregistered",
                     static_cast<unsigned long>(code), ModuleRva(address).c_str());
        }
    }
}

void DrawFrame(void* p) {
    auto* a = static_cast<FrameArgs*>(p);
    Chain& c = G->chain;
    IDXGISwapChain3*& sc3 = a->sc3;  // held in FrameArgs: released by OnPresent even after a fault
    if (FAILED(a->sc->QueryInterface(IID_PPV_ARGS(&sc3)))) {publishedSize.clear();return;}
    DXGI_SWAP_CHAIN_DESC1 d{};
    if (FAILED(sc3->GetDesc1(&d)) || !d.BufferCount || !d.Width || !d.Height) {publishedSize.clear();return;}
    if (c.built && (d.Width != c.width || d.Height != c.height || d.Format != c.format ||
                    d.BufferCount != c.bufferCount)) {
        publishedSize.clear();
        if (!WaitAll(c)) return;  // resized behind our back (no resize hook ran): rebuild
        ReleaseBuffers(c);
    }
    const FormatPath path = PathFor(d.Format);
    if (c.formatLogged != d.Format) {
        c.formatLogged = d.Format;
        if (path == FormatPath::Skip)
            SHVI_LOG("overlay: swap chain format %u not supported; not drawing", static_cast<unsigned>(d.Format));
        else if (d.Format == DXGI_FORMAT_R10G10B10A2_UNORM)
            SHVI_LOG("overlay: R10G10B10A2 swap chain: SDR values written unchanged (dim if the output is HDR10)");
        else if (path == FormatPath::Composite)
            SHVI_LOG("overlay: FP16 swap chain: composited as scRGB, paper white %.1f", kScRgbWhite);
    }
    if (path == FormatPath::Skip) {
        publishedSize.clear();
        c.width = d.Width, c.height = d.Height, c.format = d.Format;
        return;
    }
    if (!c.built && !Build(c, d)) {
        SHVI_LOG("overlay: building D3D12 state failed; overlay off");
        G->disabled = true;
        ReleaseBuffers(c);
        return;
    }

    UINT i = sc3->GetCurrentBackBufferIndex();
    if (i >= c.buffers.size()) {
        publishedSize.clear();
        return;
    }
    BufferState& b = c.buffers[i];
    const UINT64 done = c.fence->GetCompletedValue();
    if (done == UINT64_MAX) {
        FreezeGpu(c, "device removed", c.device->GetDeviceRemovedReason());
        return;
    }
    // The allocator is indexed by back buffer. ImGui rotates its own
    // buffers by draw number. Protect both even when a Present is skipped.
    if (b.fenceValue > done || (c.fenceLast > done && c.fenceLast - done >= c.backendFrames)) {
        ++c.skippedBusy;
        if (timing::active() && (c.skippedBusy <= 5 || c.skippedBusy % 60 == 0))
            SHVI_LOG("[perf gpu] t=%llu skipped=%llu index=%u done=%llu need=%llu submitted=%llu",
                     timing::stamp(), c.skippedBusy, i, done, b.fenceValue, c.fenceLast);
        return;
    }
    b.retireAtlas();  // its last signal has completed
    c.hudUploads.reap();
    // Explicit preload can start shader compilation before a one-frame
    // flare. Neither startup atlases nor normal drawImage requests opt in.
    if(warmLighting.exchange(false)&&!c.lighting)PrepareLighting(c);
    ID3D12Resource*& bb = a->bb;
    if (FAILED(sc3->GetBuffer(i, IID_PPV_ARGS(&bb)))) {
        publishedSize.clear();
        return;
    }
    if (G->faultNextFrame) {  // testing::FaultNextFrame: fault with the back buffer held
        G->faultNextFrame = false;
        *static_cast<volatile int*>(nullptr) = 1;
    }
    D3D12_CPU_DESCRIPTOR_HANDLE rtv = c.rtvHeap->GetCPUDescriptorHandleForHeapStart();
    rtv.ptr += SIZE_T(i) * c.rtvSize;
    c.device->CreateRenderTargetView(bb, nullptr, rtv);
    HRESULT reset = b.alloc->Reset();
    if (SUCCEEDED(reset)) reset = c.list->Reset(b.alloc, nullptr);
    if (FAILED(reset)) {
        FreezeGpu(c, "reset", reset);
        return;
    }

    std::shared_ptr<const draw::Frame>& frame = a->frame;
    frame = G->list ? G->list->Front() : nullptr;
    // Stale cut-off: ticks publish every frame, so a generation that stops moving means ticks stopped.
    const ULONGLONG now = GetTickCount64();
    const std::uint64_t gen = G->list ? G->list->Generation() : 0;
    if (gen != G->seenGeneration || G->generationSeenAt == 0) {
        G->seenGeneration = gen;
        G->generationSeenAt = now;
    }
    const bool stale = now - G->generationSeenAt > kStaleFrameMs;
    const auto drawStart=timing::active()?timing::stamp():0;
    PrepareTextures(c, frame && !stale ? frame.get() : nullptr, &a->views, done);  // texture uploads go first in the list

    const bool composite = path == FormatPath::Composite;
    D3D12_RESOURCE_BARRIER barriers[2] = {
        Transition(bb, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET),
        Transition(c.offscreen, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET),
    };
    c.list->ResourceBarrier(composite ? 2 : 1, barriers);
    if(frame&&!stale&&motionAvailable.load(std::memory_order_relaxed)){
        for(const auto& item:*frame){
            if(item.kind!=draw::Item::Kind::MotionBlur)continue;
            if(std::uint32_t(now)-item.rgba<=140)DrawMotion(c,bb,rtv,item);
            break; // never more than one sampling pass per presented frame
        }
    }
    D3D12_CPU_DESCRIPTOR_HANDLE imguiRtv = rtv;
    if (composite) {
        imguiRtv = c.offscreenRtvHeap->GetCPUDescriptorHandleForHeapStart();
        const float transparent[4] = {0, 0, 0, 0};
        c.list->ClearRenderTargetView(imguiRtv, transparent, 0, nullptr);
    }
    c.list->OMSetRenderTargets(1, &imguiRtv, FALSE, nullptr);
    D3D12_VIEWPORT vp{0, 0, float(d.Width), float(d.Height), 0, 1};
    D3D12_RECT sr{0, 0, LONG(d.Width), LONG(d.Height)};
    c.list->RSSetViewports(1, &vp);
    c.list->RSSetScissorRects(1, &sr);
    c.list->SetDescriptorHeaps(1, &c.srvHeap);

    ImGui::SetCurrentContext(c.imgui);
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(float(d.Width), float(d.Height));
    io.DeltaTime = 1.0f / 60.0f;
    ImGui_ImplDX12_NewFrame();
    ImGui::NewFrame();
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    if (frame && !stale) DrawItems(c, b, dl, *frame, a->views, float(d.Width), float(d.Height),
                                   composite?c.offscreen:bb,imguiRtv,now);
    RunHud(c, b, dl, io.DisplaySize);
    if (G->testPattern) dl->AddRectFilled(ImVec2(8, 8), ImVec2(72, 40), IM_COL32(255, 0, 255, 255));
    ImGui::Render();
    auto* data=ImGui::GetDrawData();
    const auto drawReady=drawStart?timing::stamp():0;
    unsigned updates=0;
    if (data->Textures) {
        for (auto* tex : *data->Textures) {
            if (tex->Status!=ImTextureStatus_WantCreate && tex->Status!=ImTextureStatus_WantUpdates) continue;
            ++updates;
            // The owned upload is retired with this allocator. No separate
            // queue submission or CPU wait when a new glyph first appears.
            b.atlasUploads.push_back(nullptr);
            ImGui_ImplDX12_UpdateTextureInFrame(tex, c.list, &b.atlasUploads.back());
            if (ImGui_ImplDX12_TextureUploadFailed()) {
                FreezeGpu(c, "recording atlas upload");
                return;
            }
        }
    }
    ImGui_ImplDX12_RenderDrawData(data, c.list);
    const auto rendered=drawStart?timing::stamp():0;
    if (ImGui_ImplDX12_TextureUploadFailed()) {
        FreezeGpu(c, "UI texture upload");
        return;
    }

    if (composite) {
        auto toSrv = Transition(c.offscreen, D3D12_RESOURCE_STATE_RENDER_TARGET,
                                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        c.list->ResourceBarrier(1, &toSrv);
        c.list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
        c.list->RSSetViewports(1, &vp);
        c.list->RSSetScissorRects(1, &sr);
        c.list->SetGraphicsRootSignature(c.compositeRoot);
        c.list->SetPipelineState(c.compositePso);
        c.list->SetDescriptorHeaps(1, &c.srvHeap);
        c.list->SetGraphicsRootDescriptorTable(0, c.offscreenSrvGpu);
        c.list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        c.list->DrawInstanced(3, 1, 0, 0);
    }

    // Back buffer bound as RTV 0 for the callbacks (ImGui left its own state behind).
    c.list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    c.list->RSSetViewports(1, &vp);
    c.list->RSSetScissorRects(1, &sr);
    PresentContext ctx{d.Width, d.Height, static_cast<std::uint32_t>(d.Format), i, sc3, c.device, c.queue, c.list,
                       bb, rtv.ptr};
    RunCallbacks(ctx);

    auto barrier = Transition(bb, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
    c.list->ResourceBarrier(1, &barrier);
    if (HRESULT hr = c.list->Close(); FAILED(hr)) {
        // A callback broke the list (closed it, recorded something invalid). Executing it could
        // remove the game's device; drop the frame and turn the overlay off instead.
        publishedSize.clear();
        G->disabled = true;
        SHVI_LOG("overlay: command list Close failed (0x%08lX) after the present callbacks; overlay off for "
                 "this session", static_cast<unsigned long>(hr));
        return;
    }
    ID3D12CommandList* lists[] = {c.list};
    c.queue->ExecuteCommandLists(1, lists);
    const UINT64 next = c.fenceLast + 1;
    if (const HRESULT hr = c.queue->Signal(c.fence, next); FAILED(hr)) {
        FreezeGpu(c, "queue signal", hr);
        return;
    }
    b.fenceValue = c.fenceLast = next;
    if(G->enabled && !G->disabled && G->haveChain && c.built && c.sc==a->sc)
        publishedSize.publish(c.width,c.height,GetTickCount64());
    else publishedSize.clear();
    ++G->frames;
    if (drawStart) {
        const auto queued=timing::stamp();
        if (updates || queued-drawStart>=3000)
            SHVI_LOG("[perf overlay] t=%llu atlas=%u prep=%llu render=%llu queue=%llu flight=%llu",
                     drawStart,updates,drawReady-drawStart,rendered-drawReady,queued-rendered,next-done);
    }
}

// The swap chain's queue from the creation hooks (AddRef'd), or null.
ID3D12CommandQueue* TakeCreationQueue(IDXGISwapChain* sc) {
    std::lock_guard<std::mutex> lock(G->mapMu);
    auto it = G->queues.find(sc);
    if (it == G->queues.end()) return nullptr;
    it->second->AddRef();
    return it->second;
}

bool Attach(IDXGISwapChain* sc, ID3D12CommandQueue* queue, QueueSource source) {
    publishedSize.clear();
    ID3D12Device* device = nullptr;
    if (FAILED(queue->GetDevice(IID_PPV_ARGS(&device)))) {
        queue->Release();
        return false;
    }
    Chain& c = G->chain;
    if (c.device) {  // re-attach after a re-created swap chain: drop everything bound to the old device/queue
        if (!WaitAll(c)) {
            device->Release();
            queue->Release();
            return false;
        }
        ReleaseBuffers(c);
        DropTextureGpu(c);
        if (c.backendInit) {
            ImGui::SetCurrentContext(c.imgui);
            ImGui_ImplDX12_Shutdown();
            c.backendInit = false;
        }
        SafeRelease(c.srvHeap);
        std::memset(c.srvUsed, 0, sizeof(c.srvUsed));
        SafeRelease(c.compositePso);
        SafeRelease(c.compositeRoot);
        SafeRelease(c.fence);
        c.fenceLast = 0;
        if (c.event) CloseHandle(std::exchange(c.event, nullptr));
        SafeRelease(c.queue);
        SafeRelease(c.device);
    }
    c.sc = sc;
    c.queue = queue;  // keeps the reference
    c.device = device;
    c.source = source;
    G->haveChain = true;
    SHVI_LOG("overlay: attached (queue via %s) to swap chain %p",
             source == QueueSource::Creation ? "creation hook" : "ExecuteCommandLists", static_cast<void*>(sc));
    return true;
}

// True when sc is the swap chain the overlay draws on (attaching it if it is the first).
bool SelectChain(IDXGISwapChain* sc, ID3D12CommandQueue* lastDirect) {
    if (G->haveChain) {
        if (G->chain.sc == sc) {
            G->othersSinceOurs = 0;
            return true;
        }
        if (!G->loggedOther) {
            G->loggedOther = true;
            SHVI_LOG("overlay: another swap chain %p presents; passed through", static_cast<void*>(sc));
        }
        // Takeover: the game replaced its swap chain (fullscreen/HDR toggle, device recovery) and the
        // old one stopped presenting. A D3D12 swap chain seen by the creation hooks takes its place.
        if (++G->othersSinceOurs < kTakeoverPresents) return false;
        ID3D12CommandQueue* q = TakeCreationQueue(sc);
        if (!q) return false;
        IDXGISwapChain* old = G->chain.sc;
        SHVI_LOG("overlay: swap chain %p stopped presenting; %p takes over", static_cast<void*>(old),
                 static_cast<void*>(sc));
        {
            std::lock_guard<std::mutex> lock(G->mapMu);
            if (auto it = G->queues.find(old); it != G->queues.end()) {
                it->second->Release();
                G->queues.erase(it);
            }
        }
        G->othersSinceOurs = 0;
        G->loggedOther = false;
        return Attach(sc, q, QueueSource::Creation);
    }
    if (ID3D12CommandQueue* q = TakeCreationQueue(sc)) return Attach(sc, q, QueueSource::Creation);

    // Late attach: a swap chain created before Install. Use the last DIRECT queue that
    // executed on this thread, if it belongs to the swap chain's device.
    if (G->fallbackGaveUp) return false;
    if (lastDirect) {
        ID3D12Device* scDevice = nullptr;
        ID3D12Device* qDevice = nullptr;
        bool match = SUCCEEDED(sc->GetDevice(IID_PPV_ARGS(&scDevice))) &&
                     SUCCEEDED(lastDirect->GetDevice(IID_PPV_ARGS(&qDevice))) && scDevice == qDevice;
        SafeRelease(scDevice);
        SafeRelease(qDevice);
        if (match) {
            lastDirect->AddRef();
            return Attach(sc, lastDirect, QueueSource::ExecuteFallback);
        }
    }
    if (++G->unmatchedPresents >= kFallbackPresents) {
        G->fallbackGaveUp = true;
        SHVI_LOG("overlay: no D3D12 queue found for the presenting swap chain after %d presents; "
                 "only swap chains created from now on can attach", kFallbackPresents);
    }
    return false;
}

void OnPresent(IDXGISwapChain* sc, ID3D12CommandQueue* lastDirect) {
    lastPresentMs.store(GetTickCount64(),std::memory_order_release);
    const auto start=timing::active()?timing::stamp():0;
    std::lock_guard<std::recursive_mutex> lock(G->mu);
    const auto got=start?timing::stamp():0;
    if (!G->enabled || G->disabled || !SelectChain(sc, lastDirect)) return;
    FrameArgs a;
    a.sc = sc;
    DWORD code = 0;
    void* addr = nullptr;
    if (!SehRun(&DrawFrame, &a, &code, &addr)) {
        publishedSize.clear();
        G->disabled = true;
        SHVI_LOG("overlay: fault 0x%08lX at %s on the present thread; overlay off for this session",
                 static_cast<unsigned long>(code), ModuleRva(addr).c_str());
    }
    // Success or fault: nothing the step acquired outlives the present.
    SafeRelease(a.bb);
    SafeRelease(a.sc3);
    if (start) {
        static timing::Presents timings;
        timings.add(start,got,timing::stamp());
    }
}

void OnResize(IDXGISwapChain* sc) {
    std::lock_guard<std::recursive_mutex> lock(G->mu);
    if (!G->haveChain || G->chain.sc != sc) return;
    publishedSize.clear();
    if (!WaitAll(G->chain)) return;
    ReleaseBuffers(G->chain);
}

// Record only the original call, separately from overlay work.
void MeasureReturn(UINT64 start, HRESULT hr) {
    if (!start) return;
    const auto us = timing::stamp() - start;
    if (us >= 40000 || FAILED(hr))
        SHVI_LOG("[perf driver] t=%llu us=%llu hr=0x%08lX", start, us, static_cast<unsigned long>(hr));
}

// ------------------------------------------------------------------ hooks
HRESULT STDMETHODCALLTYPE HookPresent(IDXGISwapChain* sc, UINT sync, UINT flags) {
    ID3D12CommandQueue* lastDirect = std::exchange(t_lastDirect, nullptr);
    if (t_depth == 0 && !(flags & DXGI_PRESENT_TEST)) OnPresent(sc, lastDirect);
    const auto start = t_depth == 0 && !(flags & DXGI_PRESENT_TEST) && timing::active() ? timing::stamp() : 0;
    ++t_depth;
    HRESULT hr = G->origPresent(sc, sync, flags);
    --t_depth;
    MeasureReturn(start, hr);
    return hr;
}

HRESULT STDMETHODCALLTYPE HookPresent1(IDXGISwapChain1* sc, UINT sync, UINT flags,
                                       const DXGI_PRESENT_PARAMETERS* params) {
    ID3D12CommandQueue* lastDirect = std::exchange(t_lastDirect, nullptr);
    if (t_depth == 0 && !(flags & DXGI_PRESENT_TEST)) OnPresent(sc, lastDirect);
    const auto start = t_depth == 0 && !(flags & DXGI_PRESENT_TEST) && timing::active() ? timing::stamp() : 0;
    ++t_depth;
    HRESULT hr = G->origPresent1(sc, sync, flags, params);
    --t_depth;
    MeasureReturn(start, hr);
    return hr;
}

HRESULT STDMETHODCALLTYPE HookResizeBuffers(IDXGISwapChain* sc, UINT count, UINT w, UINT h, DXGI_FORMAT f,
                                            UINT flags) {
    if (t_depth == 0) OnResize(sc);
    ++t_depth;
    HRESULT hr = G->origResizeBuffers(sc, count, w, h, f, flags);
    --t_depth;
    return hr;
}

HRESULT STDMETHODCALLTYPE HookResizeBuffers1(IDXGISwapChain3* sc, UINT count, UINT w, UINT h, DXGI_FORMAT f,
                                             UINT flags, const UINT* nodeMasks, IUnknown* const* queues) {
    if (t_depth == 0) OnResize(sc);
    ++t_depth;
    HRESULT hr = G->origResizeBuffers1(sc, count, w, h, f, flags, nodeMasks, queues);
    --t_depth;
    return hr;
}

void STDMETHODCALLTYPE HookExecute(ID3D12CommandQueue* q, UINT n, ID3D12CommandList* const* lists) {
    if (q && q->GetDesc().Type == D3D12_COMMAND_LIST_TYPE_DIRECT) t_lastDirect = q;
    G->origExecute(q, n, lists);
}

// A new swap chain: remember its queue if it is a D3D12 one.
void Created(IUnknown* device, IDXGISwapChain* sc) {
    if (!device || !sc) return;
    ID3D12CommandQueue* q = nullptr;
    if (FAILED(device->QueryInterface(IID_PPV_ARGS(&q)))) return;  // D3D11 and others: not ours
    {
        std::lock_guard<std::mutex> lock(G->mapMu);
        auto& slot = G->queues[sc];
        if (slot) slot->Release();
        slot = q;
    }
    // Same address as the swap chain we draw on: the old one is gone, start over on the next present.
    std::lock_guard<std::recursive_mutex> lock(G->mu);
    if (G->haveChain && G->chain.sc == sc) {
        publishedSize.clear();
        Chain& c = G->chain;
        if (!WaitAll(c)) return;
        ReleaseBuffers(c);
        c.sc = nullptr;
        G->haveChain = false;
        G->loggedOther = false;
        SHVI_LOG("overlay: swap chain %p was re-created; re-attaching on its next present", static_cast<void*>(sc));
    }
}

HRESULT STDMETHODCALLTYPE HookCreateSwapChain(IDXGIFactory* f, IUnknown* device, DXGI_SWAP_CHAIN_DESC* desc,
                                              IDXGISwapChain** out) {
    ++t_depth;
    HRESULT hr = G->origCreateSwapChain(f, device, desc, out);
    --t_depth;
    if (SUCCEEDED(hr) && out && *out) Created(device, *out);
    return hr;
}

HRESULT STDMETHODCALLTYPE HookCreateForHwnd(IDXGIFactory2* f, IUnknown* device, HWND hwnd,
                                            const DXGI_SWAP_CHAIN_DESC1* desc,
                                            const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fs, IDXGIOutput* output,
                                            IDXGISwapChain1** out) {
    ++t_depth;
    HRESULT hr = G->origCreateForHwnd(f, device, hwnd, desc, fs, output, out);
    --t_depth;
    if (SUCCEEDED(hr) && out && *out) Created(device, *out);
    return hr;
}

HRESULT STDMETHODCALLTYPE HookCreateForCoreWindow(IDXGIFactory2* f, IUnknown* device, IUnknown* window,
                                                  const DXGI_SWAP_CHAIN_DESC1* desc, IDXGIOutput* output,
                                                  IDXGISwapChain1** out) {
    ++t_depth;
    HRESULT hr = G->origCreateForCoreWindow(f, device, window, desc, output, out);
    --t_depth;
    if (SUCCEEDED(hr) && out && *out) Created(device, *out);
    return hr;
}

HRESULT STDMETHODCALLTYPE HookCreateForComposition(IDXGIFactory2* f, IUnknown* device,
                                                   const DXGI_SWAP_CHAIN_DESC1* desc, IDXGIOutput* output,
                                                   IDXGISwapChain1** out) {
    ++t_depth;
    HRESULT hr = G->origCreateForComposition(f, device, desc, output, out);
    --t_depth;
    if (SUCCEEDED(hr) && out && *out) Created(device, *out);
    return hr;
}

// ------------------------------------------------------------------ install
struct Targets {
    void* present = nullptr;
    void* present1 = nullptr;
    void* resize = nullptr;
    void* resize1 = nullptr;
    void* createSwapChain = nullptr;
    void* createForHwnd = nullptr;
    void* createForCoreWindow = nullptr;
    void* createForComposition = nullptr;
    void* execute = nullptr;
};

void* Slot(void* obj, int slot) { return (*static_cast<void***>(obj))[slot]; }

// Throwaway factory, WARP device, queue, hidden 1x1 window and swap chain: read the code
// addresses from their vtables, then release everything.
bool FindTargets(Targets* t, std::string* err) {
    const Slots s = VtableSlots();
    IDXGIFactory4* factory = nullptr;
    IDXGIAdapter* warp = nullptr;
    ID3D12Device* device = nullptr;
    ID3D12CommandQueue* queue = nullptr;
    IDXGISwapChain1* sc = nullptr;
    HWND hwnd = nullptr;
    const wchar_t* cls = L"shvi_overlay_probe";
    HINSTANCE inst = GetModuleHandleW(nullptr);
    bool ok = false;
    do {
        if (FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)))) { *err = "CreateDXGIFactory2"; break; }
        t->createSwapChain = Slot(factory, s.fCreateSwapChain);
        t->createForHwnd = Slot(factory, s.fCreateForHwnd);
        t->createForCoreWindow = Slot(factory, s.fCreateForCoreWindow);
        t->createForComposition = Slot(factory, s.fCreateForComposition);
        if (FAILED(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)))) { *err = "EnumWarpAdapter"; break; }
        if (FAILED(D3D12CreateDevice(warp, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)))) {
            *err = "D3D12CreateDevice(WARP)";
            break;
        }
        D3D12_COMMAND_QUEUE_DESC qd{};
        qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        if (FAILED(device->CreateCommandQueue(&qd, IID_PPV_ARGS(&queue)))) { *err = "CreateCommandQueue"; break; }
        t->execute = Slot(queue, s.qExecuteCommandLists);
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = inst;
        wc.lpszClassName = cls;
        RegisterClassW(&wc);
        hwnd = CreateWindowExW(0, cls, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, inst, nullptr);
        if (!hwnd) { *err = "CreateWindowExW"; break; }
        DXGI_SWAP_CHAIN_DESC1 sd{};
        sd.Width = 1;
        sd.Height = 1;
        sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        sd.SampleDesc.Count = 1;
        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.BufferCount = 2;
        sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        if (FAILED(factory->CreateSwapChainForHwnd(queue, hwnd, &sd, nullptr, nullptr, &sc))) {
            *err = "CreateSwapChainForHwnd";
            break;
        }
        t->present = Slot(sc, s.scPresent);
        t->present1 = Slot(sc, s.scPresent1);
        t->resize = Slot(sc, s.scResizeBuffers);
        t->resize1 = Slot(sc, s.scResizeBuffers1);
        ok = true;
    } while (false);
    SafeRelease(sc);
    SafeRelease(queue);
    SafeRelease(device);
    SafeRelease(warp);
    SafeRelease(factory);
    if (hwnd) DestroyWindow(hwnd);
    UnregisterClassW(cls, inst);
    return ok;
}

struct HookSpec {
    const char* name;
    void* target;
    void* detour;
    void** orig;
};

bool InstallOnce(draw::DrawList* list) {
    G = new Global;  // lives for the process: hooks may run until exit
    G->list = list;
    Targets t;
    std::string err;
    if (!FindTargets(&t, &err)) {
        SHVI_LOG("overlay: probe failed at %s; overlay off", err.c_str());
        return false;
    }
    MH_STATUS st = MH_Initialize();
    if (st != MH_OK && st != MH_ERROR_ALREADY_INITIALIZED) {
        SHVI_LOG("overlay: MH_Initialize failed (%s); overlay off", MH_StatusToString(st));
        return false;
    }
    const HookSpec specs[] = {
        {"Present", t.present, reinterpret_cast<void*>(&HookPresent), reinterpret_cast<void**>(&G->origPresent)},
        {"Present1", t.present1, reinterpret_cast<void*>(&HookPresent1), reinterpret_cast<void**>(&G->origPresent1)},
        {"ResizeBuffers", t.resize, reinterpret_cast<void*>(&HookResizeBuffers),
         reinterpret_cast<void**>(&G->origResizeBuffers)},
        {"ResizeBuffers1", t.resize1, reinterpret_cast<void*>(&HookResizeBuffers1),
         reinterpret_cast<void**>(&G->origResizeBuffers1)},
        {"CreateSwapChain", t.createSwapChain, reinterpret_cast<void*>(&HookCreateSwapChain),
         reinterpret_cast<void**>(&G->origCreateSwapChain)},
        {"CreateSwapChainForHwnd", t.createForHwnd, reinterpret_cast<void*>(&HookCreateForHwnd),
         reinterpret_cast<void**>(&G->origCreateForHwnd)},
        {"CreateSwapChainForCoreWindow", t.createForCoreWindow, reinterpret_cast<void*>(&HookCreateForCoreWindow),
         reinterpret_cast<void**>(&G->origCreateForCoreWindow)},
        {"CreateSwapChainForComposition", t.createForComposition, reinterpret_cast<void*>(&HookCreateForComposition),
         reinterpret_cast<void**>(&G->origCreateForComposition)},
        {"ExecuteCommandLists", t.execute, reinterpret_cast<void*>(&HookExecute),
         reinterpret_cast<void**>(&G->origExecute)},
    };
    std::vector<void*> created;
    for (const HookSpec& h : specs) {
        st = MH_CreateHook(h.target, h.detour, h.orig);
        if (st != MH_OK) {
            SHVI_LOG("overlay: hook %s at %s failed (%s); overlay off", h.name, ModuleRva(h.target).c_str(),
                     MH_StatusToString(st));
            for (void* c : created) MH_RemoveHook(c);
            return false;
        }
        created.push_back(h.target);
    }
    for (void* c : created) {
        st = MH_EnableHook(c);
        if (st != MH_OK) {
            SHVI_LOG("overlay: enabling hook at %s failed (%s); overlay off", ModuleRva(c).c_str(),
                     MH_StatusToString(st));
            for (void* r : created) MH_RemoveHook(r);
            return false;
        }
    }
    SHVI_LOG("overlay: DXGI hooks in (Present %s, ResizeBuffers %s, CreateSwapChainForHwnd %s)",
             ModuleRva(t.present).c_str(), ModuleRva(t.resize).c_str(), ModuleRva(t.createForHwnd).c_str());
    return true;
}

}  // namespace

bool Install(draw::DrawList* list) {
    static std::once_flag once;
    static bool ok = false;
    std::call_once(once, [list] { ok = InstallOnce(list); });
    return ok;
}

bool MotionBlurAvailable() {
    return motionAvailable.load(std::memory_order_relaxed);
}

bool PresentSeen(){
    const auto last=lastPresentMs.load(std::memory_order_acquire);
    return last&&G&&G->enabled.load()&&!G->disabled.load()&&GetTickCount64()-last<2000;
}

DrawSize GetDrawSize() noexcept {
    return publishedSize.get(GetTickCount64());
}

Status GetStatus() {
    Status s{};
    if (!G) return s;
    std::lock_guard<std::recursive_mutex> lock(G->mu);
    s.attached = G->haveChain;
    s.source = G->haveChain ? G->chain.source : QueueSource::None;
    s.frames = G->frames;
    s.width = G->chain.width;
    s.height = G->chain.height;
    s.format = static_cast<std::uint32_t>(G->chain.format);
    s.disabled = G->disabled;
    return s;
}

int RegisterPresent(PresentFn fn, void* user) {
    if (!fn || !G) return SHVI_E_INVALID_ARG;
    std::lock_guard<std::recursive_mutex> lock(G->mu);
    for (auto& cb : G->callbacks)
        if (cb.first == fn && cb.second == user) return SHVI_E_INVALID_ARG;
    G->callbacks.emplace_back(fn, user);
    return SHVI_OK;
}

int UnregisterPresent(PresentFn fn, void* user) {
    if (!fn || !G) return SHVI_E_INVALID_ARG;
    std::lock_guard<std::recursive_mutex> lock(G->mu);
    for (auto it = G->callbacks.begin(); it != G->callbacks.end(); ++it) {
        if (it->first == fn && it->second == user) {
            G->callbacks.erase(it);
            return SHVI_OK;
        }
    }
    return SHVI_E_INVALID_ARG;
}

void EndHudCallback(const shvi_vise_draw_v1* draw) {
    if(G)HudCanvas::rotate(draw,G->hudSequence);
}

int RegisterHud(shvi_vise_hud_fn fn, void* user) {
    if (!fn || !G) return SHVI_E_INVALID_ARG;
    std::lock_guard lock(G->mu);
    for (const auto& item : G->hud)
        if (item.fn == fn && item.user == user) return SHVI_E_INVALID_ARG;
    if (G->hud.size() >= 128 || G->hudSequence==UINTPTR_MAX) return SHVI_E_FAILED;
    try {
        G->hud.push_back({fn, user, ++G->hudSequence});
        return SHVI_OK;
    } catch (...) {
        return SHVI_E_FAILED;
    }
}

int UnregisterHud(shvi_vise_hud_fn fn, void* user) {
    if (!fn || !G) return SHVI_E_INVALID_ARG;
    std::lock_guard lock(G->mu);
    const auto removed = std::erase_if(G->hud, [&](const HudBinding& item) {
        if(item.fn!=fn || item.user!=user)return false;
        if(auto* frame=HudCanvas::current;frame && frame->owner==item.id)frame->owner=0;
        G->hudImages.drop(item.id);
        return true;
    });
    return removed ? SHVI_OK : SHVI_E_INVALID_ARG;
}

void SetEnabled(bool on) {
    if (!G) return;
    std::lock_guard<std::recursive_mutex> lock(G->mu);
    if(!on)publishedSize.clear();
    if (G->enabled != on) SHVI_LOG("overlay: %s", on ? "enabled" : "disabled by the core (inert)");
    G->enabled = on;
}
// Decode only files registered at bootstrap, outside the render loop and without
// holding the texture/device locks. Upload, fence retirement and readiness remain
// entirely on Present. Dynamic files and a failed warm-up use the usual path.
void WarmRegisteredImages() {
    try {
        auto& t = Tex();
        std::vector<std::pair<std::uint32_t,std::wstring>> files;
        {
            std::lock_guard lock(t.mu);
            for(const auto& [id,e]:t.map){
                if(!e.path.empty() && e.state==TexState::Pending && !e.pixels&&!e.decoding)
                    files.emplace_back(id,e.path);
                if(files.size()==16)break;
            }
        }
        size_t budget=32u*1024*1024;
        for(const auto& [id,path]:files){
            if(!budget)break;
            const auto start=timing::active()?timing::stamp():0;
            auto px=std::make_shared<std::vector<std::uint8_t>>();
            std::string why;
            UINT w=0,h=0;
            std::shared_ptr<Animation> animation;
            if(!DecodeImage(path,px.get(),&w,&h,&why,&animation,(std::min)(budget,size_t(16)*1024*1024)))continue;
            {
                std::lock_guard lock(t.mu);
                auto it=t.map.find(id);
                if(it==t.map.end() || it->second.state!=TexState::Pending ||
                   it->second.path!=path || it->second.pixels||it->second.decoding)continue;
                it->second.pixels=px;
                it->second.startup=true;
                it->second.animation=std::move(animation);
                it->second.width=w;it->second.height=h;
                if(t.startupImages.size()<16)t.startupImages.push_back(id);
                budget-=px->size();
            }
            if(start)SHVI_LOG("[perf texture] warm=%u size=%ux%u decodeUs=%llu",id,w,h,
                               static_cast<unsigned long long>(timing::stamp()-start));
        }
    } catch(...) {} // optional prefetch must not abort startup
}
std::uint32_t TextureAdd(const std::wstring& path, void* owner) {
    constexpr std::size_t kMaxTextures = 4096;  // a plugin that loads in a loop runs out here, not out of memory
    const DWORD attr = path.empty() ? INVALID_FILE_ATTRIBUTES : GetFileAttributesW(path.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY)) return 0;
    TextureStore& t = Tex();
    std::lock_guard<std::mutex> lock(t.mu);
    for (const auto& [id, e] : t.map)
        if (e.owner == owner && _wcsicmp(e.path.c_str(), path.c_str()) == 0) return id;
    if (t.map.size() >= kMaxTextures) {
        SHVI_LOG("overlay: %zu images registered; %s refused", t.map.size(), Utf8(path).c_str());
        return 0;
    }
    const std::uint32_t id = t.nextId++;
    TexEntry e;
    e.path = path;
    e.owner = owner;
    t.map.emplace(id, std::move(e));
    return id;
}

bool TextureExists(std::uint32_t id) {
    TextureStore& t = Tex();
    bool start=false;
    {
        std::lock_guard lock(t.mu);
        auto it=t.map.find(id);
        if(it==t.map.end())return false;
        start=QueueDecode(t,id,it->second);
    }
    if(start)StartDecoding(t);
    return true;
}
void Preload(void* owner,const int* ids,int count){
    if(!owner||!ids||count<=0)return;
    auto& t=Tex();
    bool start=false;
    {
        std::lock_guard lock(t.mu);
        for(int i=0;i<(std::min)(count,4096)&&t.decodeQueue.size()<64;++i){
            if(ids[i]<=0)continue;
            const auto found=t.map.find(std::uint32_t(ids[i]));
            if(found==t.map.end()||found->second.owner!=owner)continue;
            auto& e=found->second;
            if(!e.preload){
                warmLighting.store(true);
                if(e.state==TexState::Pending&&e.pixels&&!e.startup&&!e.path.empty()&&t.preloadImages.size()<64){
                    try{t.preloadImages.push_back(found->first);}catch(...){}
                }
                e.preload=true;
            }
            start=QueueDecode(t,found->first,e)||start;
        }
    }
    if(start)StartDecoding(t);
}

PixelSource PixelSnapshot(void* owner, std::uint32_t id){
    if(!owner||!id)return {};
    auto& store=Tex();
    std::lock_guard lock(store.mu);
    const auto it=store.map.find(id);
    if(it==store.map.end())return {};
    const auto& e=it->second;
    if(e.owner!=owner||!e.path.empty()||!e.pixels||!e.revision||e.state==TexState::Failed)return {};
    return {e.pixels,e.revision,int(e.width),int(e.height)};
}
std::uint32_t Pixels(void* owner,std::uint32_t id,const std::uint32_t* bgra,int width,int height) {
    if(!owner||!bgra||width<1||height<1||width>int(kMaxTextureSide)||height>int(kMaxTextureSide))return 0;
    auto& t=Tex();
    const size_t bytes=size_t(width)*height*4;
    if(bytes>16*1024*1024)return 0;
    auto px=std::make_shared<std::vector<std::uint8_t>>(bytes);
    for(size_t i=0;i<bytes;i+=4){
        auto v=bgra[i/4];
        (*px)[i]=uint8_t(v>>16);(*px)[i+1]=uint8_t(v>>8);(*px)[i+2]=uint8_t(v);(*px)[i+3]=uint8_t(v>>24);
    }
    std::lock_guard lock(t.mu);
    size_t total=bytes;
    for(const auto& [key,item]:t.map)if(key!=id&&item.path.empty()&&item.pixels)total+=item.pixels->size();
    if(total>64*1024*1024)return 0;
    if(id){
        auto entry=t.map.find(id);
        if(entry==t.map.end()||entry->second.owner!=owner||!entry->second.path.empty()||!entry->second.pixels)return 0;
        auto& e=entry->second;
        if(e.res||e.slot!=kNoSlot)t.retired.push_back({e.res,e.slot,0,false});
    }else{
        if(t.map.size()>=4096||t.nextId>INT_MAX)return 0;
        id=t.nextId++;
    }
    auto& e=t.map[id];
    const auto nextRevision=e.revision+1;
    e={};e.owner=owner;e.pixels=std::move(px);e.width=UINT(width);e.height=UINT(height);
    e.revision=nextRevision;
    return id;
}
bool ImageSize(std::uint32_t id,int& width,int& height,int* frames,int* duration){
    auto& t=Tex();std::lock_guard lock(t.mu);auto e=t.map.find(id);
    if(e==t.map.end()||!e->second.width||e->second.state==TexState::Failed)return false;
    const auto* a=e->second.animation.get();
    width=int(e->second.width/(a?a->tiles.columns:1u));
    height=int(e->second.height/(a?a->tiles.rows:1u));
    if(frames)*frames=a?int(a->ends.size()):1;
    if(duration)*duration=a&&a->ends.size()>1?int(a->ends.back()):0;
    return true;
}
// A ViceHook release evicts a decoded file but leaves the registration
// intact. SHVI canvas.release keeps its established destruction semantics.
bool DropDecoded(void* owner,std::uint32_t id){
    if(!owner||!id)return false;
    auto& t=Tex();
    std::lock_guard lock(t.mu);
    const auto it=t.map.find(id);
    if(it==t.map.end()||it->second.owner!=owner)return false;
    auto& e=it->second;
    if(e.res||e.slot!=kNoSlot)t.retired.push_back({e.res,e.slot,0,false});
    e.res=nullptr;
    e.slot=kNoSlot;
    e.state=TexState::Pending;
    // An editable image has no file backing. Keep the original bytes.
    if(e.path.empty())return true;
    if(e.decoding)std::erase(t.decodeQueue,id);
    ++e.revision;
    e.decoding=false;
    e.pixels.reset();
    e.animation.reset();
    e.header={};
    e.width=e.height=0;
    e.preload=e.startup=false;
    e.touched=0;
    return true;
}
bool HeaderSize(std::uint32_t id,int& width,int& height,int* frames,int* duration) try {
    auto& t=Tex();
    image_metadata::Size m;
    std::wstring path;
    std::uint64_t revision{};
    {
        std::lock_guard lock(t.mu);
        const auto it=t.map.find(id);
        if(it==t.map.end()||it->second.state==TexState::Failed)return false;
        auto& e=it->second;
        const auto* a=e.animation.get();
        if(e.width&&e.height){
            m={int(e.width/(a?a->tiles.columns:1u)),int(e.height/(a?a->tiles.rows:1u)),
                a?int(a->ends.size()):1,a&&a->ends.size()>1?int(a->ends.back()):0};
        }else if(e.header.width)m=e.header;
        else {path=e.path;revision=e.revision;}
    }
    if(!m.width){
        if(!image_metadata::read(path.c_str(),kMaxTextureSide,m))return false;
        std::lock_guard lock(t.mu);
        const auto it=t.map.find(id);
        if(it==t.map.end()||it->second.revision!=revision||it->second.path!=path||
           it->second.state==TexState::Failed)return false;
        it->second.header=m;
    }
    width=m.width;height=m.height;
    if(frames)*frames=m.frames;
    if(duration)*duration=m.duration;
    return true;
}catch(...){return false;}
bool FreeImage(void* owner,std::uint32_t id){
    if(!owner||!id)return false;
    auto& t=Tex();std::lock_guard lock(t.mu);auto it=t.map.find(id);
    if(it==t.map.end()||it->second.owner!=owner)return false;
    if(it->second.res||it->second.slot!=kNoSlot)t.retired.push_back({it->second.res,it->second.slot,0,false});
    t.map.erase(it);return true;
}
void TextureFreeOwner(void* owner) {
    if (!owner) return;
    TextureStore& t = Tex();
    std::lock_guard<std::mutex> lock(t.mu);
    for (auto it = t.map.begin(); it != t.map.end();) {
        if (it->second.owner != owner) {
            ++it;
            continue;
        }
        // The GPU side goes when the frames that may draw it are done (PrepareTextures, present thread).
        if (it->second.res || it->second.slot != kNoSlot) t.retired.push_back({it->second.res, it->second.slot, 0, false});
        it = t.map.erase(it);
    }
}

std::wstring ImagePath(const std::wstring& moduleFile, const std::wstring& path) {
    if (path.empty()) return {};
    std::wstring p = path;
    for (wchar_t& ch : p)
        if (ch == L'/') ch = L'\\';
    const bool absolute = (p.size() >= 2 && p[1] == L':') || p[0] == L'\\';
    if (!absolute) {
        const auto slash = moduleFile.find_last_of(L"\\/");
        if (slash == std::wstring::npos) return {};  // no folder to be relative to
        p = moduleFile.substr(0, slash + 1) + p;
    }
    wchar_t buf[MAX_PATH * 2];
    const DWORD n = GetFullPathNameW(p.c_str(), static_cast<DWORD>(std::size(buf)), buf, nullptr);
    return n > 0 && n < std::size(buf) ? std::wstring(buf, n) : p;
}

namespace testing {
void FaultNextFrame() {
    if (!G) return;
    std::lock_guard<std::recursive_mutex> lock(G->mu);
    G->faultNextFrame = true;
}
TextureCounts GetTextureCounts() {
    TextureStore& t = Tex();
    std::lock_guard<std::mutex> lock(t.mu);
    TextureCounts n{static_cast<std::uint32_t>(t.map.size()), 0, static_cast<std::uint32_t>(t.retired.size())};
    for (const auto& [id, e] : t.map) n.onGpu += e.res != nullptr;
    return n;
}
}  // namespace testing

void SetTestPattern(bool on) {
    if (!G) return;
    std::lock_guard<std::recursive_mutex> lock(G->mu);
    G->testPattern = on;
}

}  // namespace shvi::overlay
