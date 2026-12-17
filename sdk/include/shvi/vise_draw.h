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

/* Render thread only. Never call game natives from a HUD callback. */
typedef void (VISE_CALL *shvi_vise_hud_fn)(void* user, const shvi_vise_draw_v1* draw);

#ifdef __cplusplus
}
static_assert(offsetof(shvi_vise_draw_v1, draw_rect) == 24);
static_assert(offsetof(shvi_vise_draw_v1, measure_text) == 56);
static_assert(sizeof(shvi_vise_draw_v1) == 64);
#endif
