// GENERIC. The shared draw layer behind the SDK's UI_* contract (sdk/include/shvi/vi_ui.hpp), built on
// every platform (win64, sim, ps5).
//
//   script thread                                   present / flip thread (platform)
//   UI_DRAW_RECT -> draw::Rect ─┐
//   UI_DRAW_TEXT -> draw::Text ─┴> List() back ── FinishTick ──> Front() -> the platform's renderer
//   UI_DISABLE_MENU_CONTROLS -> draw::DisableMenuControls -> Platform::DisableMenuControls
//
// The producer (fibers and tick callbacks) appends to the back frame; FinishTick publishes it at the end
// of each tick, or clears it when no script ran (gate closed, online guard latched) so a menu vanishes
// instead of staying frozen. The consumer reads the newest published frame and redraws it if presents
// outpace ticks. A published frame is immutable and shared: the consumer keeps it alive while drawing.
//
// Each platform binds the three UI_* names to the functions below in its own way (Windows: the profile's
// engine table; PS5: the runtime's native backend), draws Front() with its own renderer, and sets a
// Platform for what only it can do.
#pragma once
#include <atomic>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>
#include <utility>

namespace shvi::draw {

// UI_DRAW_TEXT's font argument. Anything else draws with the regular face.
inline constexpr int kFontRegular = 0, kFontBold = 1, kFontDisplay = 2, kFontCount = 3;

struct Item {
    // Image (ABI 1.11 draw_image): a texture the platform's renderer owns, tinted by rgba. h <= 0 keeps the
    // image's aspect ratio: only the renderer knows its size. A renderer without textures skips it.
    enum class Kind : std::uint8_t { Rect, Text, Image, Line, Polygon, ClipPush, ClipPop, MotionBlur,
                                     Gradient, ImageAdd, MaskPush, MaskPop } kind = Kind::Rect;
    float x = 0, y = 0, w = 0, h = 0;  // normalised 0..1, top-left (text: anchor per align, top of line)
    std::uint32_t rgba = 0;            // 0xRRGGBBAA
    std::uint32_t texture = 0;         // Image: the renderer's texture id
    float scale = 0.35f;
    int align = 0;                     // 0 left, 1 centre, 2 right
    int font = kFontRegular;
    std::string text;
    std::vector<float> points;
    float u0=0,v0=0,u1=1,v1=1;
    int imageFrame=-1;  // automatic playback, or an explicit zero-based index
    bool operator==(const Item&) const=default;
    std::uint32_t tr{},br{},bl{};  // Gradient: rgba is top left
    // MaskPush: window-relative alpha grid, w/h in pixels. A null grid is a
    // paired no-op, never an instruction to close the enclosing mask.
    std::shared_ptr<const std::vector<std::uint8_t>> mask;
};
using Frame = std::vector<Item>;

class DrawList;
DrawList& List();
class DrawList {
public:
    DrawList();
    // Producer side (one thread).
    void AddRect(float x, float y, float w, float h, std::uint32_t rgba);
    // align is clamped to 0..2; a font outside 0..kFontCount-1 becomes kFontRegular; the text is copied.
    void AddText(std::string_view text, float x, float y, float scale, std::uint32_t rgba, int align,
                 int font = kFontRegular);
    void AddImage(std::uint32_t texture, float x, float y, float w, float h, std::uint32_t rgba);
    void AddShape(Item item) { Store(std::move(item),true); }
    // Only List() is eligible for thread-local layer recording. Private lists and
    // transient effects keep their ordinary single-producer behaviour.
    using Recorder=void(*)(Item&&);
    void RecordTo(Recorder callback) { recorder_=callback; recorded_={}; }
    // Producer or active thread-local recorder only. A worker placing a layer
    // outside a recording has its own scope and must use only Cursor().
    static constexpr std::size_t maxScopes=128, maskLimit=16, maskBudget=4u*1024u*1024u;
    std::size_t ClipDepth() const { return Scope().clips; }
    std::size_t ScopeDepth() const { return Scope().depth; }
    bool ClipSuppressed() const { return Scope().blocked(); }
    bool MaskRoom(std::size_t size) const;
    void CloseClips(); // close masks and clips, retaining the frame byte charge
    // Recheck nested layer placements and all workers together, in paint order.
    static void ResolveScopes(Frame& items);
    const Frame& BackItems() const { return back_; }
    std::size_t Cursor() const { return cursor_.load(std::memory_order_relaxed); }
    // Transfer a private, fully recorded worker list after the writer has
    // surrendered it. Never take the concurrent script producer's back list.
    Frame TakeItems(){Frame items;items.swap(back_);clips_={};return items;}
    void PublishShared(std::shared_ptr<const Frame> next);
    // One transient request carried in the same immutable frame as the HUD.
    // This item owns no texture, callback or plugin address.
    bool AddMotionBlur(std::uint32_t at,float cx,float cy,float px,float py,
                       float meter,float strength,float brake,float pulse) {
        auto unit=[](float f){return f>=0.f&&f<=1.f;};
        if(clips_.blocked()||back_.size()+clips_.depth>=shapeLimit||!unit(cx)||!unit(cy)||!unit(px)||!unit(py)||
           !(meter>=.005f&&meter<=.6f)||!unit(strength)||!unit(brake)||!unit(pulse)||
           (strength<.025f&&brake<.025f&&pulse<.025f))return false;
        Item it;
        it.kind=Item::Kind::MotionBlur;
        it.x=cx;it.y=cy;it.w=px;it.h=py;it.u0=meter;it.v0=strength;
        it.u1=brake;it.v1=pulse;it.rgba=at;
        Push(std::move(it));
        return true;
    }
    void Publish();  // back -> front, back cleared
    void Clear();    // publish an empty frame and drop pending back items
    std::size_t Pending() const { return back_.size(); }
    // Consumer side (any thread).
    std::shared_ptr<const Frame> Front() const;  // never null
    std::uint64_t Generation() const;            // increments on each Publish/Clear

private:
    inline static thread_local Recorder recorder_{};
    std::atomic<std::size_t> cursor_{};
    void Push(Item&& item){
        back_.push_back(std::move(item));
        // One writer. Workers need ordering, never access to the actual items.
        cursor_.store(Cursor()+1,std::memory_order_relaxed);
    }
    static constexpr std::size_t shapeLimit=8192, clipLimit=64;
    struct ClipState {
        using K=Item::Kind;
        struct Entry { bool mask, valid; };
        Entry open[maxScopes];
        std::size_t depth, clips, masks, liveClips, bytes;
        // Keep rejected starts off the render queue. Their matching ends
        // must never pop a parent, including when masks and clips alternate.
        std::bitset<shapeLimit> rejected;
        std::size_t refused, refusedMasks;
        bool blocked() const { return refused!=0; }
        bool allow(const Item& item,bool room);
        std::size_t closing(K kind);
        K pop();
    };
    ClipState clips_{};
    inline static thread_local ClipState recorded_{};
    bool Recording() const { return recorder_ && this==&List(); }
    const ClipState& Scope() const { return Recording()?recorded_:clips_; }
    void Store(Item&& item,bool bounded=false);
    void Swap(Frame next);
    Frame back_;
    mutable std::mutex mu_;
    std::shared_ptr<const Frame> front_;
    std::uint64_t gen_ = 0;
};

void FinishTick(bool pluginsRan);  // true: Publish, false: Clear

// What a platform does itself.
class Platform {
public:
    virtual ~Platform() = default;
    // Keep the menu's buttons away from the game this frame (UI_DISABLE_MENU_CONTROLS).
    virtual void DisableMenuControls() = 0;
};
void SetPlatform(Platform* p);  // nullptr: DisableMenuControls does nothing

// The UI_* contract, in vi_ui.hpp's argument order. Call from the script thread.
void Rect(float x, float y, float w, float h, std::uint32_t rgba);
void Text(const char* utf8, float x, float y, float scale, std::int32_t font, std::uint32_t rgba, std::int32_t align);
void DisableMenuControls();

}  // namespace shvi::draw
