#pragma once
#include <vise.h>

#ifdef __cplusplus
extern "C" {
#endif

/* VISE ABI 1.4 drawing prefix. Coordinates are pixels from the top left.
 * Colors are straight RGBA in [0, 1]. Text alignment is 0 left, 1 centered,
 * or 2 right. The table and context are borrowed for one callback only. */
typedef struct shvi_vise_draw_v1 {
    uint32_t size;
    void* ctx;
    float viewport_width;
    float viewport_height;

    void (VISE_CALL *draw_rect)(void* ctx, float x, float y, float w, float h,
        float r, float g, float b, float a, float rounding);
    void (VISE_CALL *draw_rect_outline)(void* ctx, float x, float y, float w, float h,
        float r, float g, float b, float a, float rounding, float thickness);
    void (VISE_CALL *draw_line)(void* ctx, float x1, float y1, float x2, float y2,
        float r, float g, float b, float a, float thickness);
    void (VISE_CALL *draw_text)(void* ctx, float x, float y, vise_str_view_t text, float font_scale,
        float r, float g, float b, float a, int32_t align);
    void (VISE_CALL *measure_text)(void* ctx, vise_str_view_t text, float font_scale,
        float* out_width, float* out_height);
} shvi_vise_draw_v1;

/* Keep the ABI 1.4 prefix unchanged. Inspect base.size before accessing a
 * complete extension. All addresses and the context expire with this HUD call.
 * Weight: 0 regular, 1 semibold, 2 bold. Direction: 0 horizontal, 1 vertical.
 * Canvas ids belong to the registering plugin. Updates copy straight RGBA8,
 * with a zero stride meaning tightly packed rows. Creation returns 0 on
 * failure. Update and draw return 1 only on successful submission.
 * SHVI host limits: size_px in (0, 128], 16 nested clips, canvas dimensions
 * 1..4096, at most 64 canvases and 64 MiB of current pixels per plugin.
 * A plugin shares these limits and its per-frame budget across its callbacks.
 * GPU or descriptor exhaustion can refuse a draw without changing the image. */
typedef struct shvi_vise_draw_ext_v1 {
    shvi_vise_draw_v1 base;
    void (VISE_CALL *draw_text_px)(void* ctx, float x, float y, vise_str_view_t text, float size_px,
        int32_t weight, float r, float g, float b, float a, int32_t align);
    void (VISE_CALL *measure_text_px)(void* ctx, vise_str_view_t text, float size_px, int32_t weight,
        float* out_width, float* out_height);
    void (VISE_CALL *draw_rect_gradient)(void* ctx, float x, float y, float w, float h,
        float r0, float g0, float b0, float a0, float r1, float g1, float b1, float a1, int32_t direction);
    void (VISE_CALL *push_clip_rect)(void* ctx, float x, float y, float w, float h);
    void (VISE_CALL *pop_clip_rect)(void* ctx);
    uint32_t (VISE_CALL *create_canvas)(void* ctx, uint32_t width, uint32_t height);
    int32_t (VISE_CALL *update_canvas)(void* ctx, uint32_t id, const uint8_t* rgba, size_t byte_len,
        uint32_t stride_bytes);
    int32_t (VISE_CALL *draw_canvas)(void* ctx, uint32_t id, float x, float y, float w, float h,
        float r, float g, float b, float a);
    void (VISE_CALL *destroy_canvas)(void* ctx, uint32_t id);
} shvi_vise_draw_ext_v1;

#define SHVI_VISE_DRAW_1_8_SIZE ((uint32_t)offsetof(shvi_vise_draw_ext_v1, draw_rect_gradient))
#define SHVI_VISE_DRAW_1_10_SIZE ((uint32_t)sizeof(shvi_vise_draw_ext_v1))

/* Render thread only. Never call game natives from a HUD callback. */
typedef void (VISE_CALL *shvi_vise_hud_fn)(void* user, const shvi_vise_draw_v1* draw);

#ifdef __cplusplus
}
static_assert(offsetof(shvi_vise_draw_v1, draw_rect) == 24);
static_assert(offsetof(shvi_vise_draw_v1, measure_text) == 56);
static_assert(sizeof(shvi_vise_draw_v1) == 64);
static_assert(offsetof(shvi_vise_draw_ext_v1, base) == 0);
static_assert(offsetof(shvi_vise_draw_ext_v1, draw_text_px) == 64);
static_assert(SHVI_VISE_DRAW_1_8_SIZE == 80);
static_assert(SHVI_VISE_DRAW_1_10_SIZE == 136);
#endif
