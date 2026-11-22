#include "de_gfx.h"
#include "gfx.h"
#if __has_include("pillarix_icon.h")
#include "pillarix_icon.h"
#else
#define PILLARIX_ICON_W 46
#define PILLARIX_ICON_H 54
#define PILLARIX_ICON_CUSTOM 0
static const uint32_t pillarix_start_icon[1] = { 0 };
#endif

static DeRect g_clip = { 0, 0, SCREEN_W, SCREEN_H };
static DeColor g_wp_top;
static DeColor g_wp_bot;
static DeColor g_wp_glow1;
static DeColor g_wp_glow2;

static inline uint32_t pack_rgb(uint8_t r, uint8_t g, uint8_t b) {
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static inline void blend_pixel(int32_t x, int32_t y, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (!user_fb || a == 0) return;
    if (x < g_clip.x || x >= g_clip.x + g_clip.w || y < g_clip.y || y >= g_clip.y + g_clip.h) return;
    if (x < 0 || x >= SCREEN_W || y < 0 || y >= SCREEN_H) return;

    uint32_t idx = (uint32_t)(y * SCREEN_W + x);
    if (a == 255) {
        ((uint32_t*)user_fb)[idx] = pack_rgb(r, g, b);
        return;
    }
    uint8_t br = user_fb[idx].Red;
    uint8_t bg = user_fb[idx].Green;
    uint8_t bb = user_fb[idx].Blue;
    uint8_t inv = (uint8_t)(255 - a);
    user_fb[idx].Red   = (uint8_t)(((uint32_t)r * a + (uint32_t)br * inv) >> 8);
    user_fb[idx].Green = (uint8_t)(((uint32_t)g * a + (uint32_t)bg * inv) >> 8);
    user_fb[idx].Blue  = (uint8_t)(((uint32_t)b * a + (uint32_t)bb * inv) >> 8);
}

void de_gfx_init(const DeTheme* theme) {
    gfx_init();
    de_gfx_reset_clip();
    de_gfx_build_wallpaper(theme);
}

void de_gfx_build_wallpaper(const DeTheme* theme) {
    g_wp_top = theme->wp_top;
    g_wp_bot = theme->wp_bot;
    g_wp_glow1 = theme->wp_glow1;
    g_wp_glow2 = theme->wp_glow2;
}

void de_gfx_draw_wallpaper(void) {
    if (!user_fb) return;
    uint64_t* fb64 = (uint64_t*)user_fb;

    for (int32_t y = 0; y < SCREEN_H; y++) {
        int32_t t = (y * 256) / SCREEN_H;
        int32_t r = g_wp_top.r + (((g_wp_bot.r - g_wp_top.r) * t) >> 8);
        int32_t g = g_wp_top.g + (((g_wp_bot.g - g_wp_top.g) * t) >> 8);
        int32_t b = g_wp_top.b + (((g_wp_bot.b - g_wp_top.b) * t) >> 8);

        int32_t d1 = y - 280;
        if (d1 < 0) d1 = -d1;
        if (d1 < 220) {
            int32_t k = (220 - d1) / 5;
            r += (g_wp_glow1.r * k) >> 8;
            g += (g_wp_glow1.g * k) >> 8;
            b += (g_wp_glow1.b * k) >> 8;
        }
        int32_t d2 = y - 760;
        if (d2 < 0) d2 = -d2;
        if (d2 < 240) {
            int32_t k = (240 - d2) / 5;
            r += (g_wp_glow2.r * k) >> 8;
            g += (g_wp_glow2.g * k) >> 8;
            b += (g_wp_glow2.b * k) >> 8;
        }
        if (r > 255) r = 255;
        if (g > 255) g = 255;
        if (b > 255) b = 255;

        uint32_t c32 = pack_rgb((uint8_t)r, (uint8_t)g, (uint8_t)b);
        uint64_t c64 = ((uint64_t)c32 << 32) | (uint64_t)c32;
        uint64_t* row = fb64 + y * (SCREEN_W / 2);
        for (int32_t x = 0; x < SCREEN_W / 2; x++) {
            row[x] = c64;
        }
    }
}

void de_gfx_swap(void) {
    swapBuffers();
}

void de_gfx_set_clip(DeRect r) {
    int32_t x1 = de_clamp(r.x, 0, SCREEN_W);
    int32_t y1 = de_clamp(r.y, 0, SCREEN_H);
    int32_t x2 = de_clamp(r.x + r.w, 0, SCREEN_W);
    int32_t y2 = de_clamp(r.y + r.h, 0, SCREEN_H);
    g_clip.x = x1;
    g_clip.y = y1;
    g_clip.w = (x2 > x1) ? (x2 - x1) : 0;
    g_clip.h = (y2 > y1) ? (y2 - y1) : 0;
}

void de_gfx_reset_clip(void) {
    g_clip.x = 0; g_clip.y = 0;
    g_clip.w = SCREEN_W; g_clip.h = SCREEN_H;
}

void de_gfx_blit_rgb32(int32_t dx, int32_t dy, int32_t w, int32_t h, const uint32_t* src, int32_t src_stride) {
    if (!user_fb || !src || w <= 0 || h <= 0) return;
    int32_t x1 = de_clamp(dx, g_clip.x, g_clip.x + g_clip.w);
    int32_t y1 = de_clamp(dy, g_clip.y, g_clip.y + g_clip.h);
    int32_t x2 = de_clamp(dx + w, g_clip.x, g_clip.x + g_clip.w);
    int32_t y2 = de_clamp(dy + h, g_clip.y, g_clip.y + g_clip.h);
    if (x1 >= x2 || y1 >= y2) return;

    uint32_t* fb32 = (uint32_t*)user_fb;
    int32_t cw = x2 - x1;
    int32_t sx0 = x1 - dx;
    for (int32_t py = y1; py < y2; py++) {
        uint32_t* dst_row = fb32 + py * SCREEN_W + x1;
        const uint32_t* src_row = src + (py - dy) * src_stride + sx0;
        for (int32_t px = 0; px < cw; px++) {
            dst_row[px] = src_row[px];
        }
    }
}

void de_gfx_fill_rect(int32_t x, int32_t y, int32_t w, int32_t h, DeColor c) {
    if (!user_fb || w <= 0 || h <= 0 || c.a == 0) return;
    int32_t x1 = de_clamp(x, g_clip.x, g_clip.x + g_clip.w);
    int32_t y1 = de_clamp(y, g_clip.y, g_clip.y + g_clip.h);
    int32_t x2 = de_clamp(x + w, g_clip.x, g_clip.x + g_clip.w);
    int32_t y2 = de_clamp(y + h, g_clip.y, g_clip.y + g_clip.h);
    if (x1 >= x2 || y1 >= y2) return;

    if (c.a == 255) {
        uint32_t col = pack_rgb(c.r, c.g, c.b);
        uint32_t* fb32 = (uint32_t*)user_fb;
        for (int32_t py = y1; py < y2; py++) {
            uint32_t* row = fb32 + py * SCREEN_W + x1;
            for (int32_t px = 0; px < (x2 - x1); px++) row[px] = col;
        }
        return;
    }

    uint8_t a = c.a;
    uint8_t inv = (uint8_t)(255 - a);
    uint32_t ra = (uint32_t)c.r * a;
    uint32_t ga = (uint32_t)c.g * a;
    uint32_t ba = (uint32_t)c.b * a;
    for (int32_t py = y1; py < y2; py++) {
        UserPixel* row = user_fb + py * SCREEN_W + x1;
        for (int32_t px = 0; px < (x2 - x1); px++) {
            row[px].Red   = (uint8_t)((ra + (uint32_t)row[px].Red * inv) >> 8);
            row[px].Green = (uint8_t)((ga + (uint32_t)row[px].Green * inv) >> 8);
            row[px].Blue  = (uint8_t)((ba + (uint32_t)row[px].Blue * inv) >> 8);
        }
    }
}

void de_gfx_stroke_rect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t thick, DeColor c) {
    if (thick <= 0 || w <= 0 || h <= 0) return;
    de_gfx_fill_rect(x, y, w, thick, c);
    de_gfx_fill_rect(x, y + h - thick, w, thick, c);
    de_gfx_fill_rect(x, y + thick, thick, h - 2 * thick, c);
    de_gfx_fill_rect(x + w - thick, y + thick, thick, h - 2 * thick, c);
}

void de_gfx_fill_round_rect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t rad, DeColor c) {
    if (w <= 0 || h <= 0 || c.a == 0) return;
    if (rad <= 0) { de_gfx_fill_rect(x, y, w, h, c); return; }
    if (rad > w / 2) rad = w / 2;
    if (rad > h / 2) rad = h / 2;

    if (h - 2 * rad > 0) de_gfx_fill_rect(x, y + rad, w, h - 2 * rad, c);
    if (w - 2 * rad > 0) {
        de_gfx_fill_rect(x + rad, y, w - 2 * rad, rad, c);
        de_gfx_fill_rect(x + rad, y + h - rad, w - 2 * rad, rad, c);
    }

    int32_t r2 = rad * rad;
    int32_t cx_r = x + w - rad;
    int32_t cy_b = y + h - rad;

    for (int32_t dy = 0; dy < rad; dy++) {
        for (int32_t dx = 0; dx < rad; dx++) {
            int32_t dist2 = (rad - 1 - dx) * (rad - 1 - dx) + (rad - 1 - dy) * (rad - 1 - dy);
            if (dist2 <= r2) {
                blend_pixel(x + dx, y + dy, c.r, c.g, c.b, c.a);
                blend_pixel(cx_r + (rad - 1 - dx), y + dy, c.r, c.g, c.b, c.a);
                blend_pixel(x + dx, cy_b + (rad - 1 - dy), c.r, c.g, c.b, c.a);
                blend_pixel(cx_r + (rad - 1 - dx), cy_b + (rad - 1 - dy), c.r, c.g, c.b, c.a);
            }
        }
    }
}

void de_gfx_stroke_round_rect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t rad, DeColor c) {
    if (w <= 2 || h <= 2 || c.a == 0) return;
    if (rad <= 0) { de_gfx_stroke_rect(x, y, w, h, 1, c); return; }
    if (rad > w / 2) rad = w / 2;
    if (rad > h / 2) rad = h / 2;

    de_gfx_fill_rect(x + rad, y, w - 2 * rad, 1, c);
    de_gfx_fill_rect(x + rad, y + h - 1, w - 2 * rad, 1, c);
    de_gfx_fill_rect(x, y + rad, 1, h - 2 * rad, c);
    de_gfx_fill_rect(x + w - 1, y + rad, 1, h - 2 * rad, c);

    int32_t r_out = rad * rad;
    int32_t r_in = (rad - 2) * (rad - 2);
    if (rad < 2) r_in = 0;
    int32_t cx_r = x + w - rad;
    int32_t cy_b = y + h - rad;

    for (int32_t dy = 0; dy < rad; dy++) {
        for (int32_t dx = 0; dx < rad; dx++) {
            int32_t ox = rad - 1 - dx;
            int32_t oy = rad - 1 - dy;
            int32_t d2 = ox * ox + oy * oy;
            if (d2 <= r_out && d2 >= r_in) {
                blend_pixel(x + dx, y + dy, c.r, c.g, c.b, c.a);
                blend_pixel(cx_r + ox, y + dy, c.r, c.g, c.b, c.a);
                blend_pixel(x + dx, cy_b + oy, c.r, c.g, c.b, c.a);
                blend_pixel(cx_r + ox, cy_b + oy, c.r, c.g, c.b, c.a);
            }
        }
    }
}

void de_gfx_draw_shadow(int32_t x, int32_t y, int32_t w, int32_t h, int32_t rad, int32_t spread) {
    for (int32_t i = spread; i >= 1; i -= 2) {
        uint8_t a = (uint8_t)(28 / (i / 2 + 1));
        de_gfx_fill_round_rect(x - i, y - i + 4, w + i * 2, h + i * 2, rad + i, DE_RGBA(0, 0, 0, a));
    }
}

void de_gfx_fill_circle(int32_t cx, int32_t cy, int32_t r, DeColor c) {
    if (r <= 0 || c.a == 0) return;
    int32_t r2 = r * r;
    for (int32_t dy = -r; dy <= r; dy++) {
        for (int32_t dx = -r; dx <= r; dx++) {
            if (dx * dx + dy * dy <= r2) {
                blend_pixel(cx + dx, cy + dy, c.r, c.g, c.b, c.a);
            }
        }
    }
}

int32_t de_gfx_char_advance(char ch) {
    return get_glyph_metrics(ch).advance_x;
}

int32_t de_gfx_draw_char(char ch, int32_t x, int32_t y, DeColor c) {
    GlyphMetrics g = get_glyph_metrics(ch);
    if (font_bitmaps && g.width > 0 && g.rows > 0) {
        int32_t gx = x + g.bitmap_left;
        int32_t gy = y - g.bitmap_top;
        for (int row = 0; row < g.rows; row++) {
            int32_t py = gy + row;
            if (py < g_clip.y || py >= g_clip.y + g_clip.h) continue;
            for (int col = 0; col < g.width; col++) {
                int32_t px = gx + col;
                if (px < g_clip.x || px >= g_clip.x + g_clip.w) continue;
                uint32_t idx = g.pixel_offset + (uint32_t)(row * g.width + col);
                if (idx < font_hdr->bitmap_size) {
                    uint8_t alpha = font_bitmaps[idx];
                    if (alpha > 0) {
                        uint8_t fa = (uint8_t)(((uint32_t)alpha * (uint32_t)c.a) / 255);
                        if (fa > 0) blend_pixel(px, py, c.r, c.g, c.b, fa);
                    }
                }
            }
        }
    }
    return g.advance_x;
}

void de_gfx_draw_text(const char* text, int32_t x, int32_t y, DeColor c) {
    if (!text || !font_bitmaps) return;
    int32_t cx = x;
    for (int i = 0; text[i] != '\0'; i++) {
        cx += de_gfx_draw_char(text[i], cx, y, c);
    }
}

uint32_t de_gfx_measure_text(const char* text) {
    return measureText(text);
}

void de_gfx_draw_icon(int icon_id, int32_t x, int32_t y, int32_t size, DeColor accent) {
    if (icon_id == 0) {
        de_gfx_fill_round_rect(x, y, size, size, 10, DE_RGB(46, 134, 222));
        de_gfx_fill_round_rect(x + 7, y + 12, size - 14, size - 20, 4, DE_RGB(116, 185, 255));
        de_gfx_fill_round_rect(x + 7, y + 9, (size - 14) / 2, 7, 3, DE_RGB(164, 212, 255));
    } else if (icon_id == 1) {
        de_gfx_fill_round_rect(x, y, size, size, 10, DE_RGB(34, 42, 58));
        de_gfx_stroke_round_rect(x, y, size, size, 10, accent);
        int32_t bw = 5;
        de_gfx_fill_rect(x + 9,  y + size - 16, bw, 8,  DE_RGB(61, 174, 233));
        de_gfx_fill_rect(x + 17, y + size - 24, bw, 16, DE_RGB(46, 204, 165));
        de_gfx_fill_rect(x + 25, y + size - 20, bw, 12, DE_RGB(154, 108, 255));
        de_gfx_fill_rect(x + 33, y + size - 28, bw, 20, DE_RGB(255, 189, 46));
    } else if (icon_id == 2) {
        de_gfx_fill_round_rect(x, y, size, size, 10, DE_RGB(20, 22, 28));
        de_gfx_stroke_round_rect(x, y, size, size, 10, DE_RGB(88, 96, 114));
        de_gfx_draw_text(">_", x + 10, y + size / 2 + 6, DE_RGB(80, 250, 123));
    } else if (icon_id == 3) {
        de_gfx_fill_round_rect(x, y, size, size, 10, DE_RGB(72, 82, 104));
        de_gfx_fill_circle(x + size / 2, y + size / 2, size / 3 - 2, DE_RGB(220, 228, 240));
        de_gfx_fill_circle(x + size / 2, y + size / 2, size / 6, DE_RGB(72, 82, 104));
    } else {
#if PILLARIX_ICON_CUSTOM
        for (int32_t py = 0; py < PILLARIX_ICON_H; py++) {
            for (int32_t px = 0; px < PILLARIX_ICON_W; px++) {
                uint32_t argb = pillarix_start_icon[py * PILLARIX_ICON_W + px];
                uint8_t a = (uint8_t)(argb >> 24);
                if (a > 0) {
                    uint8_t r = (uint8_t)((argb >> 16) & 0xFF);
                    uint8_t g = (uint8_t)((argb >> 8) & 0xFF);
                    uint8_t b = (uint8_t)(argb & 0xFF);
                    blend_pixel(x + px, y + py, r, g, b, a);
                }
            }
        }
#else
        (void)pillarix_start_icon;
        de_gfx_fill_round_rect(x, y, size, size, 12, accent);
        de_gfx_draw_text("PX", x + 11, y + size / 2 + 6, DE_RGB(255, 255, 255));
#endif
    }
}

void de_gfx_draw_cursor(int32_t mx, int32_t my) {
    static const int8_t cur_w[16] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 6, 6, 4, 4, 2, 0 };
    for (int32_t row = 0; row < 15; row++) {
        int32_t w = cur_w[row];
        for (int32_t col = 0; col <= w; col++) {
            bool edge = (col == 0 || col == w || row == 14);
            if (edge) blend_pixel(mx + col, my + row, 255, 255, 255, 255);
            else      blend_pixel(mx + col, my + row, 18, 20, 28, 255);
        }
    }
}
