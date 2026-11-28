#pragma once
#include "de_types.h"
#include "de_theme.h"

void de_gfx_init(const DeTheme* theme);
void de_gfx_build_wallpaper(const DeTheme* theme);
void de_gfx_draw_wallpaper(void);
void de_gfx_swap(void);
void de_gfx_swap_rect(int32_t x, int32_t y, int32_t w, int32_t h);

void de_gfx_set_clip(DeRect r);
void de_gfx_reset_clip(void);

void de_gfx_fill_rect(int32_t x, int32_t y, int32_t w, int32_t h, DeColor c);
void de_gfx_stroke_rect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t thick, DeColor c);
void de_gfx_fill_round_rect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t rad, DeColor c);
void de_gfx_stroke_round_rect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t rad, DeColor c);
void de_gfx_draw_shadow(int32_t x, int32_t y, int32_t w, int32_t h, int32_t rad, int32_t spread);
void de_gfx_fill_circle(int32_t cx, int32_t cy, int32_t r, DeColor c);
void de_gfx_blit_rgb32(int32_t dx, int32_t dy, int32_t w, int32_t h, const uint32_t* src, int32_t src_stride);

int32_t de_gfx_draw_char(char ch, int32_t x, int32_t y, DeColor c);
int32_t de_gfx_char_advance(char ch);
void de_gfx_draw_text(const char* text, int32_t x, int32_t y, DeColor c);
uint32_t de_gfx_measure_text(const char* text);

void de_gfx_draw_icon(int icon_id, int32_t x, int32_t y, int32_t size, DeColor accent);
void de_gfx_draw_icon_bin(const char* icon_name, int32_t x, int32_t y, int32_t size, DeColor fallback_accent);
bool de_gfx_read_plx_icon(const char* plx_path, char* out_name, int max_len);
void de_gfx_draw_cursor(int32_t mx, int32_t my);
