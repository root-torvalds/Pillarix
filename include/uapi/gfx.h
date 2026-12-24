#pragma once

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t width;
    uint32_t height;
    uint32_t pitch;
    uint32_t bpp;
} px_screen_info_t;

typedef struct {
    uint32_t a;
    uint32_t b;
    uint32_t c;
    uint32_t d;
    uint8_t  r;
    uint8_t  g;
    uint8_t  bl;
    uint8_t  al;
} px_gfx_args_t;

typedef struct {
    uint32_t x;
    uint32_t y;
    uint32_t w;
    uint32_t h;
    uint32_t x_radius;
    uint32_t y_radius;
    uint32_t mode;
    uint8_t  r;
    uint8_t  g;
    uint8_t  b;
    uint8_t  a;
} px_round_rect_args_t;

typedef struct {
    uint32_t x;
    uint32_t y;
    uint32_t w;
    uint32_t h;
    int32_t  start_angle;
    int32_t  span_angle;
    uint8_t  r;
    uint8_t  g;
    uint8_t  b;
    uint8_t  a;
} px_arc_args_t;

/* Явный _pad для 8-байтового выравнивания без compiler-specific packed */
typedef struct {
    uint64_t text;
    uint32_t x;
    uint32_t y;
    uint8_t  r;
    uint8_t  g;
    uint8_t  b;
    uint8_t  a;
    uint32_t _pad;
} px_text_args_t;

typedef struct {
    uint32_t surface_id;
    uint32_t tex_w;
    uint32_t tex_h;
    uint32_t dx;
    uint32_t dy;
    uint32_t dw;
    uint32_t dh;
    uint32_t stride_px;
    uint64_t pixels;
} px_virgl_upload_args_t;

typedef struct {
    uint32_t surface_id;
    int32_t  sx;
    int32_t  sy;
    int32_t  sw;
    int32_t  sh;
    int32_t  dx;
    int32_t  dy;
    int32_t  dw;
    int32_t  dh;
} px_virgl_blit_args_t;

PX_STATIC_ASSERT(sizeof(px_screen_info_t) == 16, "px_screen_info_t must be 16 bytes");
PX_STATIC_ASSERT(sizeof(px_gfx_args_t) == 20, "px_gfx_args_t must be 20 bytes");
PX_STATIC_ASSERT(sizeof(px_round_rect_args_t) == 32, "px_round_rect_args_t must be 32 bytes");
PX_STATIC_ASSERT(sizeof(px_arc_args_t) == 28, "px_arc_args_t must be 28 bytes");
PX_STATIC_ASSERT(sizeof(px_text_args_t) == 24, "px_text_args_t must be 24 bytes");
PX_STATIC_ASSERT(sizeof(px_virgl_upload_args_t) == 40, "px_virgl_upload_args_t must be 40 bytes");
PX_STATIC_ASSERT(sizeof(px_virgl_blit_args_t) == 36, "px_virgl_blit_args_t must be 36 bytes");

#ifdef __cplusplus
}
#endif
