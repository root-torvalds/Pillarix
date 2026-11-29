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

#define DE_ICON_MAGIC 0x4E434950u /* "PICN" */
#define DE_ICON_MAX_DIM 64
#define DE_ICON_CACHE_MAX 24

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint16_t width;
    uint16_t height;
} DeIconBinHeader;

typedef struct {
    bool     used;
    bool     ok;
    char     name[32];
    uint16_t w;
    uint16_t h;
    uint32_t pixels[DE_ICON_MAX_DIM * DE_ICON_MAX_DIM];
} DeIconCacheEntry;

static DeIconCacheEntry g_icon_cache[DE_ICON_CACHE_MAX];
static int g_icon_next_evict = 0;
int32_t g_de_screen_w = 1920;
int32_t g_de_screen_h = 1080;
static uint32_t g_wp_rows[4096];

static DeRect g_clip = { 0, 0, 1920, 1080 };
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
    PxScreenInfo si = { 1920, 1080, 1920 * 4, 32 };
    if (sys_screen_info(&si) == 0 && si.width > 0 && si.height > 0 && si.height <= 4096) {
        g_de_screen_w = (int32_t)si.width;
        g_de_screen_h = (int32_t)si.height;
    }
    gfx_init();
    de_gfx_reset_clip();
    de_gfx_build_wallpaper(theme);
    for (int i = 0; i < DE_ICON_CACHE_MAX; i++) g_icon_cache[i].used = false;
}

void de_gfx_build_wallpaper(const DeTheme* theme) {
    g_wp_top = theme->wp_top;
    g_wp_bot = theme->wp_bot;
    g_wp_glow1 = theme->wp_glow1;
    g_wp_glow2 = theme->wp_glow2;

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

        g_wp_rows[y] = pack_rgb((uint8_t)r, (uint8_t)g, (uint8_t)b);
    }
}

void de_gfx_draw_wallpaper(void) {
    if (!user_fb) return;
    uint64_t* fb64 = (uint64_t*)user_fb;

    for (int32_t y = 0; y < SCREEN_H; y++) {
        uint32_t c32 = g_wp_rows[y];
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

void de_gfx_swap_rect(int32_t x, int32_t y, int32_t w, int32_t h) {
    if (w <= 0 || h <= 0) return;
    int32_t x1 = de_clamp(x, 0, SCREEN_W);
    int32_t y1 = de_clamp(y, 0, SCREEN_H);
    int32_t x2 = de_clamp(x + w, 0, SCREEN_W);
    int32_t y2 = de_clamp(y + h, 0, SCREEN_H);
    if (x2 > x1 && y2 > y1) {
        sys_fb_flush_rect((uint32_t)x1, (uint32_t)y1, (uint32_t)(x2 - x1), (uint32_t)(y2 - y1));
    }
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

    int32_t r_fp = rad * 256 - 128;
    int32_t cx_r = x + w - rad;
    int32_t cy_b = y + h - rad;

    for (int32_t dy = 0; dy < rad; dy++) {
        int32_t oy = rad - 1 - dy;
        int64_t oy2 = (int64_t)oy * oy;
        for (int32_t dx = 0; dx < rad; dx++) {
            int32_t ox = rad - 1 - dx;
            int32_t dist_fp = (int32_t)gfx_isqrt64(((uint64_t)ox * (uint64_t)ox + (uint64_t)oy2) << 16);
            int32_t diff = dist_fp - r_fp;
            uint8_t al = 0;
            if (diff <= -128) {
                al = c.a;
            } else if (diff < 128) {
                int32_t cov = 128 - diff;
                al = (uint8_t)(((uint32_t)c.a * (uint32_t)cov) >> 8);
            }
            if (al > 0) {
                blend_pixel(x + dx, y + dy, c.r, c.g, c.b, al);
                blend_pixel(cx_r + ox, y + dy, c.r, c.g, c.b, al);
                blend_pixel(x + dx, cy_b + oy, c.r, c.g, c.b, al);
                blend_pixel(cx_r + ox, cy_b + oy, c.r, c.g, c.b, al);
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

    int32_t r_mid = (rad - 1) * 256;
    int32_t cx_r = x + w - rad;
    int32_t cy_b = y + h - rad;

    for (int32_t dy = 0; dy < rad; dy++) {
        int32_t oy = rad - 1 - dy;
        int64_t oy2 = (int64_t)oy * oy;
        for (int32_t dx = 0; dx < rad; dx++) {
            int32_t ox = rad - 1 - dx;
            int32_t dist_fp = (int32_t)gfx_isqrt64(((uint64_t)ox * (uint64_t)ox + (uint64_t)oy2) << 16);
            int32_t diff = dist_fp - r_mid;
            if (diff < 0) diff = -diff;
            if (diff < 256) {
                uint8_t al = (diff == 0) ? c.a : (uint8_t)(((uint32_t)c.a * (uint32_t)(256 - diff)) >> 8);
                if (al > 0) {
                    blend_pixel(x + dx, y + dy, c.r, c.g, c.b, al);
                    blend_pixel(cx_r + ox, y + dy, c.r, c.g, c.b, al);
                    blend_pixel(x + dx, cy_b + oy, c.r, c.g, c.b, al);
                    blend_pixel(cx_r + ox, cy_b + oy, c.r, c.g, c.b, al);
                }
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
    int32_t r_fp = r * 256;
    for (int32_t dy = -r; dy <= r; dy++) {
        int64_t dy2 = (int64_t)dy * dy;
        for (int32_t dx = -r; dx <= r; dx++) {
            int32_t dist_fp = (int32_t)gfx_isqrt64(((uint64_t)dx * (uint64_t)dx + (uint64_t)dy2) << 16);
            int32_t diff = dist_fp - r_fp;
            if (diff <= -128) {
                blend_pixel(cx + dx, cy + dy, c.r, c.g, c.b, c.a);
            } else if (diff < 128) {
                int32_t cov = 128 - diff;
                uint8_t al = (uint8_t)(((uint32_t)c.a * (uint32_t)cov) >> 8);
                if (al > 0) blend_pixel(cx + dx, cy + dy, c.r, c.g, c.b, al);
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

static const DeIconCacheEntry* load_icon_cached(const char* icon_name) {
    if (!icon_name || !icon_name[0]) return 0;

    for (int i = 0; i < DE_ICON_CACHE_MAX; i++) {
        if (g_icon_cache[i].used && de_strcmp(g_icon_cache[i].name, icon_name) == 0) {
            return g_icon_cache[i].ok ? &g_icon_cache[i] : 0;
        }
    }

    int slot = -1;
    for (int i = 0; i < DE_ICON_CACHE_MAX; i++) {
        if (!g_icon_cache[i].used) { slot = i; break; }
    }
    if (slot < 0) {
        slot = g_icon_next_evict;
        g_icon_next_evict = (g_icon_next_evict + 1) % DE_ICON_CACHE_MAX;
    }

    DeIconCacheEntry* ent = &g_icon_cache[slot];
    ent->used = true;
    ent->ok = false;
    de_strcpy(ent->name, icon_name, 32);

    char path[72];
    de_strcpy(path, "/system/bin/", 72);
    de_strcat(path, icon_name, 72);
    if (!de_ends_with(path, ".bin")) de_strcat(path, ".bin", 72);

    static uint8_t raw[sizeof(DeIconBinHeader) + DE_ICON_MAX_DIM * DE_ICON_MAX_DIM * 4];
    int n = fs_read(path, raw, sizeof(raw));
    if (n < (int)sizeof(DeIconBinHeader)) return 0;

    const DeIconBinHeader* hdr = (const DeIconBinHeader*)raw;
    if (hdr->magic != DE_ICON_MAGIC || hdr->width == 0 || hdr->height == 0 ||
        hdr->width > DE_ICON_MAX_DIM || hdr->height > DE_ICON_MAX_DIM) {
        return 0;
    }

    int need = (int)sizeof(DeIconBinHeader) + (int)hdr->width * (int)hdr->height * 4;
    if (n < need) return 0;

    ent->w = hdr->width;
    ent->h = hdr->height;
    const uint32_t* px = (const uint32_t*)(raw + sizeof(DeIconBinHeader));
    int count = (int)hdr->width * (int)hdr->height;
    for (int i = 0; i < count; i++) ent->pixels[i] = px[i];
    ent->ok = true;
    return ent;
}

bool de_gfx_read_plx_icon(const char* plx_path, char* out_name, int max_len) {
    if (!plx_path || !out_name || max_len <= 1) return false;
    uint8_t hdr[48];
    int n = fs_read(plx_path, hdr, sizeof(hdr));
    if (n < 22) return false;
    if (hdr[0] != 'P' || hdr[1] != 'L' || hdr[2] != 'X' || hdr[3] != '0') return false;
    if (hdr[16] != 'I' || hdr[17] != 'C' || hdr[18] != 'O' || hdr[19] != 'N') return false;

    int k = 0;
    for (int i = 20; i < 48 && k < max_len - 1; i++) {
        if (hdr[i] == '\0') break;
        out_name[k++] = (char)hdr[i];
    }
    out_name[k] = '\0';
    return k > 0;
}

void de_gfx_draw_icon_bin(const char* icon_name, int32_t x, int32_t y, int32_t size, DeColor fallback_accent) {
    if (icon_name && de_strcmp(icon_name, "term") == 0) {
        int32_t s = (size > 0) ? size : 24;
        int32_t rad = (s >= 28) ? 6 : 4;
        de_gfx_fill_round_rect(x, y, s, s, rad, DE_RGB(24, 28, 36));
        de_gfx_stroke_round_rect(x, y, s, s, rad, fallback_accent);
        int32_t gx = x + s / 4;
        int32_t gy = y + s / 2;
        int32_t t = (s >= 28) ? 2 : 1;
        for (int32_t d = 0; d <= s / 6; d++) {
            de_gfx_fill_rect(gx + d, gy - s / 6 + d, t + 1, t + 1, DE_RGB(80, 227, 154));
            de_gfx_fill_rect(gx + d, gy + s / 6 - d, t + 1, t + 1, DE_RGB(80, 227, 154));
        }
        de_gfx_fill_rect(x + s / 2, gy + s / 6, s / 4, t + 1, DE_RGB(230, 238, 248));
        return;
    }
    const DeIconCacheEntry* ent = load_icon_cached(icon_name);
    if (ent && ent->ok) {
        int32_t dw = (size > 0) ? size : (int32_t)ent->w;
        int32_t dh = (size > 0) ? size : (int32_t)ent->h;
        if (dw == (int32_t)ent->w && dh == (int32_t)ent->h) {
            for (int32_t py = 0; py < (int32_t)ent->h; py++) {
                for (int32_t px = 0; px < (int32_t)ent->w; px++) {
                    uint32_t argb = ent->pixels[py * ent->w + px];
                    uint8_t a = (uint8_t)(argb >> 24);
                    if (a > 0) {
                        blend_pixel(x + px, y + py,
                                    (uint8_t)((argb >> 16) & 0xFF),
                                    (uint8_t)((argb >> 8) & 0xFF),
                                    (uint8_t)(argb & 0xFF), a);
                    }
                }
            }
        } else {
            for (int32_t py = 0; py < dh; py++) {
                int32_t sy = (py * (int32_t)ent->h) / dh;
                for (int32_t px = 0; px < dw; px++) {
                    int32_t sx = (px * (int32_t)ent->w) / dw;
                    uint32_t argb = ent->pixels[sy * ent->w + sx];
                    uint8_t a = (uint8_t)(argb >> 24);
                    if (a > 0) {
                        blend_pixel(x + px, y + py,
                                    (uint8_t)((argb >> 16) & 0xFF),
                                    (uint8_t)((argb >> 8) & 0xFF),
                                    (uint8_t)(argb & 0xFF), a);
                    }
                }
            }
        }
        return;
    }

    int32_t rad = (size >= 32) ? 10 : 6;
    de_gfx_fill_round_rect(x, y, size, size, rad, fallback_accent);
    if (icon_name && icon_name[0]) {
        char lbl[3];
        lbl[0] = (icon_name[0] >= 'a' && icon_name[0] <= 'z') ? (char)(icon_name[0] - 32) : icon_name[0];
        lbl[1] = (icon_name[1] >= 'a' && icon_name[1] <= 'z') ? (char)(icon_name[1] - 32) : icon_name[1];
        lbl[2] = '\0';
        de_gfx_draw_text(lbl, x + size / 4, y + size / 2 + 5, DE_RGB(255, 255, 255));
    }
}

void de_gfx_draw_icon(int icon_id, int32_t x, int32_t y, int32_t size, DeColor accent) {
    if (icon_id == 0) {
        de_gfx_draw_icon_bin("files", x, y, size, DE_RGB(46, 134, 222));
    } else if (icon_id == 1) {
        de_gfx_draw_icon_bin("mon", x, y, size, accent);
    } else if (icon_id == 2) {
        de_gfx_draw_icon_bin("term", x, y, size, DE_RGB(20, 22, 28));
    } else if (icon_id == 3) {
        de_gfx_draw_icon_bin("settings", x, y, size, DE_RGB(72, 82, 104));
    } else {
        const DeIconCacheEntry* start_ent = load_icon_cached("start");
        if (start_ent && start_ent->ok) {
            de_gfx_draw_icon_bin("start", x, y, size, accent);
            return;
        }
#if PILLARIX_ICON_CUSTOM
        int32_t tw = (size > 0) ? size : PILLARIX_ICON_W;
        int32_t th = (size > 0) ? size : PILLARIX_ICON_H;
        for (int32_t py = 0; py < th; py++) {
            int32_t sy = (py * PILLARIX_ICON_H) / th;
            for (int32_t px = 0; px < tw; px++) {
                int32_t sx = (px * PILLARIX_ICON_W) / tw;
                uint32_t argb = pillarix_start_icon[sy * PILLARIX_ICON_W + sx];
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
        de_gfx_fill_round_rect(x, y, size, size, 8, accent);
        de_gfx_draw_text("PX", x + size / 4, y + size / 2 + 5, DE_RGB(255, 255, 255));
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
