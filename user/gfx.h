#pragma once
#include <stdint.h>
#include <stddef.h>
#define PX_USER_GFX
#include "px.h"
#include "ttf.h"

#define FONT_MAGIC 0x544E4F46u

typedef struct {
    uint8_t Blue;
    uint8_t Green;
    uint8_t Red;
    uint8_t Reserved;
} UserPixel;

typedef struct __attribute__((packed)) {
    int width;
    int rows;
    int bitmap_left;
    int bitmap_top;
    int advance_x;
    uint32_t pixel_offset;
} GlyphMetrics;

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint32_t glyph_count;
    uint32_t bitmap_size;
    uint32_t reserved;
} FontHeader;

static UserPixel* user_fb = 0;
static const FontHeader* font_hdr = 0;
static const GlyphMetrics* font_metrics = 0;
static const uint8_t* font_bitmaps = 0;

static uint8_t gfx_local_font_buf[65536];
static uint8_t gfx_ttf_raw[262144];
static TtfFont gfx_ttf_font;
static TtfContext gfx_ttf_ctx;

static inline void font_build_from_ttf(uint8_t* dst, uint32_t dst_cap) {
    int n = fs_read("/system/font.ttf", gfx_ttf_raw, sizeof(gfx_ttf_raw));
    if (n <= 0 || ttf_init(&gfx_ttf_font, gfx_ttf_raw, (uint32_t)n) != 0) return;

    ttf_ctx_init(&gfx_ttf_ctx);
    FontHeader* hdr = (FontHeader*)dst;
    GlyphMetrics* gm = (GlyphMetrics*)(dst + sizeof(FontHeader));
    uint32_t bmp_base = (uint32_t)(sizeof(FontHeader) + 256u * sizeof(GlyphMetrics));
    uint8_t* bmps = dst + bmp_base;
    uint32_t bmp_off = 0;
    uint32_t max_bmp = (dst_cap > bmp_base) ? (dst_cap - bmp_base) : 0;

    for (uint32_t c = 0; c < 256; c++) {
        gm[c].width = 0;
        gm[c].rows = 0;
        gm[c].bitmap_left = 0;
        gm[c].bitmap_top = 0;
        gm[c].advance_x = (c >= 32 && c < 127) ? 8 : 0;
        gm[c].pixel_offset = 0;

        if (c < 32 || c > 126) continue;
        const TtfGlyph* g = ttf_get_glyph(&gfx_ttf_font, &gfx_ttf_ctx, c, 16);
        if (!g) continue;
        gm[c].advance_x = g->advance;
        if (g->width <= 0 || g->height <= 0) continue;

        uint32_t sz = (uint32_t)g->width * (uint32_t)g->height;
        if (bmp_off + sz > max_bmp) continue;

        gm[c].width = g->width;
        gm[c].rows = g->height;
        gm[c].bitmap_left = g->bearing_x;
        gm[c].bitmap_top = g->bearing_y;
        gm[c].pixel_offset = bmp_off;

        const uint8_t* src = gfx_ttf_ctx.atlas + g->atlas_off;
        for (uint32_t i = 0; i < sz; i++) bmps[bmp_off + i] = src[i];
        bmp_off += sz;
    }

    hdr->magic = FONT_MAGIC;
    hdr->glyph_count = 256;
    hdr->bitmap_size = bmp_off;
    hdr->reserved = 16;
}

static inline void font_init_shm(void) {
    if (font_hdr && font_hdr->magic == FONT_MAGIC) return;

    void* shm = sys_shm_map(0);
    if (!shm) {
        int id = sys_shm_alloc(65536);
        if (id >= 0) shm = sys_shm_map(id);
    }

    /* Если слот 0 занят DE IPC ("PXIP"), используем локальный буфер процесса */
    if (!shm || *(const uint32_t*)shm == 0x50584950u) {
        shm = gfx_local_font_buf;
    }

    FontHeader* hdr = (FontHeader*)shm;
    if (hdr->magic != FONT_MAGIC) {
        static uint8_t tmp[24576];
        int n = fs_read("/system/font.bin", tmp, sizeof(tmp));
        if (n >= (int)sizeof(FontHeader)) {
            uint8_t* dst = (uint8_t*)shm;
            for (int i = 0; i < n; i++) dst[i] = tmp[i];
        }
        if (hdr->magic != FONT_MAGIC) {
            font_build_from_ttf((uint8_t*)shm, 65536);
        }
        if (hdr->magic != FONT_MAGIC) return;
    }

    font_hdr = hdr;
    font_metrics = (const GlyphMetrics*)((const uint8_t*)shm + sizeof(FontHeader));
    font_bitmaps = (const uint8_t*)shm + sizeof(FontHeader) + hdr->glyph_count * sizeof(GlyphMetrics);
}

static inline void gfx_init(void) {
    if (!user_fb) user_fb = (UserPixel*)sys_map_fb();
    font_init_shm();
}

static inline GlyphMetrics get_glyph_metrics(char c) {
    uint8_t uc = (uint8_t)c;
    if (!font_hdr || !font_metrics || uc >= font_hdr->glyph_count) {
        GlyphMetrics empty = {0, 0, 0, 0, 0, 0};
        return empty;
    }
    return font_metrics[uc];
}

static inline void swapBuffers(void) {
    sys_fb_flush();
}

static inline void drawPoint(uint32_t x, uint32_t y, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (!user_fb || x >= 1920 || y >= 1080 || a == 0) return;
    uint32_t idx = y * 1920 + x;
    if (a == 255) {
        user_fb[idx].Red = r; user_fb[idx].Green = g; user_fb[idx].Blue = b;
        return;
    }
    uint8_t br = user_fb[idx].Red, bg = user_fb[idx].Green, bb = user_fb[idx].Blue;
    user_fb[idx].Red   = (uint8_t)(((r * a) + (br * (255 - a))) >> 8);
    user_fb[idx].Green = (uint8_t)(((g * a) + (bg * (255 - a))) >> 8);
    user_fb[idx].Blue  = (uint8_t)(((b * a) + (bb * (255 - a))) >> 8);
}

static inline void drawRect(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                            uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (!user_fb || x >= 1920 || y >= 1080 || w == 0 || h == 0 || a == 0) return;
    if (x + w > 1920) w = 1920 - x;
    if (y + h > 1080) h = 1080 - y;

    if (a == 255) {
        uint32_t col = ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
        uint32_t* fb32 = (uint32_t*)user_fb;
        for (uint32_t i = 0; i < h; i++) {
            uint32_t* row = fb32 + (y + i) * 1920 + x;
            for (uint32_t j = 0; j < w; j++) {
                row[j] = col;
            }
        }
        return;
    }

    for (uint32_t i = 0; i < h; i++) {
        for (uint32_t j = 0; j < w; j++) {
            drawPoint(x + j, y + i, r, g, b, a);
        }
    }
}

static inline void fillScreen(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    drawRect(0, 0, 1920, 1080, r, g, b, a);
}

static inline int gfx_iabs(int x) { return x < 0 ? -x : x; }

static inline uint32_t gfx_isqrt64(uint64_t n) {
    uint64_t x = n, y = (x + 1) >> 1;
    while (y < x) { x = y; y = (x + n / x) >> 1; }
    return (uint32_t)x;
}

static inline void drawLine(int x0, int y0, int x1, int y1,
                            uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (a == 0) return;
    int steep = gfx_iabs(y1 - y0) > gfx_iabs(x1 - x0);
    if (steep) {
        int t = x0; x0 = y0; y0 = t;
        t = x1; x1 = y1; y1 = t;
    }
    if (x0 > x1) {
        int t = x0; x0 = x1; x1 = t;
        t = y0; y0 = y1; y1 = t;
    }

    int dx = x1 - x0;
    int dy = y1 - y0;
    if (dx == 0) {
        drawPoint((uint32_t)(steep ? y0 : x0), (uint32_t)(steep ? x0 : y0), r, g, b, a);
        return;
    }

    int32_t gradient = (dy << 16) / dx;
    int32_t intery = (y0 << 16);

    for (int x = x0; x <= x1; x++) {
        int y = intery >> 16;
        uint8_t frac = (uint8_t)((intery >> 8) & 0xFF);
        uint8_t a1 = (uint8_t)(((uint32_t)(255 - frac) * a) / 255);
        uint8_t a2 = (uint8_t)(((uint32_t)frac * a) / 255);

        if (steep) {
            if (a1 > 0) drawPoint((uint32_t)y, (uint32_t)x, r, g, b, a1);
            if (a2 > 0) drawPoint((uint32_t)(y + 1), (uint32_t)x, r, g, b, a2);
        } else {
            if (a1 > 0) drawPoint((uint32_t)x, (uint32_t)y, r, g, b, a1);
            if (a2 > 0) drawPoint((uint32_t)x, (uint32_t)(y + 1), r, g, b, a2);
        }
        intery += gradient;
    }
}

static inline void drawEllipse(int x, int y, int width, int height,
                               uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (width <= 0 || height <= 0 || a == 0) return;
    int64_t rx = width, ry = height;
    int64_t cx = 2 * x + width - 1, cy = 2 * y + height - 1;
    int64_t rx2 = rx * rx, ry2 = ry * ry;
    int64_t target = rx2 * ry2;
    int64_t norm = 2 * rx * ry * (int64_t)gfx_isqrt64((uint64_t)(rx2 + ry2));
    if (norm == 0) norm = 1;

    for (int py = y - 1; py <= y + height; py++) {
        int64_t dy = 2 * py - cy, dy2 = dy * dy * rx2;
        for (int px = x - 1; px <= x + width; px++) {
            int64_t dx = 2 * px - cx;
            int64_t diff = dx * dx * ry2 + dy2 - target;
            if (diff < 0) diff = -diff;
            int64_t dist = (diff * 256) / norm;
            if (dist < 256) {
                uint8_t al = (uint8_t)(((256 - dist) * a) / 256);
                if (al > 0) drawPoint((uint32_t)px, (uint32_t)py, r, g, b, al);
            }
        }
    }
}

static inline void fillEllipse(int x, int y, int width, int height,
                               uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (width <= 0 || height <= 0 || a == 0) return;
    int64_t rx = width, ry = height;
    int64_t cx = 2 * x + width - 1, cy = 2 * y + height - 1;
    int64_t rx2 = rx * rx, ry2 = ry * ry;
    int64_t target = rx2 * ry2;
    int64_t norm = 2 * rx * ry * (int64_t)gfx_isqrt64((uint64_t)(rx2 + ry2));
    if (norm == 0) norm = 1;

    for (int py = y - 1; py <= y + height; py++) {
        int64_t dy = 2 * py - cy, dy2 = dy * dy * rx2;
        for (int px = x - 1; px <= x + width; px++) {
            int64_t dx = 2 * px - cx;
            int64_t val = dx * dx * ry2 + dy2;
            if (val <= target) {
                drawPoint((uint32_t)px, (uint32_t)py, r, g, b, a);
            } else if (val < target + norm) {
                int64_t dist = ((val - target) * 256) / norm;
                uint8_t al = (uint8_t)(((256 - dist) * a) / 256);
                if (al > 0) drawPoint((uint32_t)px, (uint32_t)py, r, g, b, al);
            }
        }
    }
}

static const int32_t gfx_sin_table_90[91] = {
        0,  1144,  2287,  3430,  4572,  5712,  6850,  7987,  9121, 10252,
    11380, 12505, 13626, 14742, 15855, 16962, 18064, 19161, 20252, 21336,
    22415, 23486, 24550, 25607, 26656, 27697, 28729, 29753, 30767, 31772,
    32768, 33754, 34729, 35693, 36647, 37590, 38521, 39441, 40348, 41243,
    42126, 42995, 43852, 44695, 45525, 46341, 47143, 47930, 48703, 49461,
    50203, 50931, 51643, 52339, 53020, 53684, 54332, 54963, 55578, 56175,
    56756, 57319, 57865, 58393, 58903, 59396, 59870, 60326, 60764, 61183,
    61584, 61966, 62328, 62672, 62997, 63303, 63589, 63856, 64104, 64332,
    64540, 64729, 64898, 65048, 65177, 65287, 65376, 65446, 65496, 65526,
    65536
};

static inline int32_t gfx_isin16(int angle16) {
    angle16 %= 5760;
    if (angle16 < 0) angle16 += 5760;
    int sign = 1;
    if (angle16 >= 2880) { angle16 -= 2880; sign = -1; }
    if (angle16 > 1440) angle16 = 2880 - angle16;
    int deg = angle16 >> 4, frac = angle16 & 15;
    if (deg >= 90) return sign * 65536;
    int32_t v0 = gfx_sin_table_90[deg], v1 = gfx_sin_table_90[deg + 1];
    return sign * (v0 + (((v1 - v0) * frac) >> 4));
}

static inline int32_t gfx_icos16(int angle16) { return gfx_isin16(angle16 + 1440); }

static inline int gfx_iatan2_16(int64_t dx, int64_t dy_screen) {
    int64_t dy = -dy_screen;
    if (dx == 0 && dy == 0) return 0;
    int64_t ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    int64_t min_v = ax < ay ? ax : ay, max_v = ax > ay ? ax : ay;
    int64_t t = (min_v << 16) / max_v, t2 = (t * t) >> 16, one_m_t2 = 65536 - t2;
    int64_t coeff = 720 + ((163 * one_m_t2) >> 16) - ((43 * ((one_m_t2 * one_m_t2) >> 16)) >> 16);
    int angle = (int)((t * coeff) >> 16);
    if (ay > ax) angle = 1440 - angle;
    if (dx < 0) angle = 2880 - angle;
    if (dy < 0) angle = 5760 - angle;
    angle %= 5760;
    return angle < 0 ? angle + 5760 : angle;
}

static inline int gfx_angle_in_span(int ang, int start, int span) {
    if (span >= 5760 || span <= -5760) return 1;
    if (span == 0) return 0;
    if (span > 0) { int diff = (ang - start) % 5760; if (diff < 0) diff += 5760; return diff <= span; }
    int diff = (start - ang) % 5760; if (diff < 0) diff += 5760; return diff <= -span;
}

static inline void drawRoundedRect(int x, int y, int width, int height,
                                   int xRadius, int yRadius, int mode,
                                   uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (width <= 0 || height <= 0 || a == 0) return;
    int rx = xRadius, ry = yRadius;
    if (mode == QT_RELATIVE_SIZE) { rx = (width * xRadius) / 200; ry = (height * yRadius) / 200; }
    if (rx < 0) rx = 0;
    if (ry < 0) ry = 0;
    if (rx > width / 2) rx = width / 2;
    if (ry > height / 2) ry = height / 2;
    if (rx == 0 || ry == 0) {
        drawRect((uint32_t)x, (uint32_t)y, (uint32_t)width, 1, r, g, b, a);
        drawRect((uint32_t)x, (uint32_t)(y + height - 1), (uint32_t)width, 1, r, g, b, a);
        drawRect((uint32_t)x, (uint32_t)y, 1, (uint32_t)height, r, g, b, a);
        drawRect((uint32_t)(x + width - 1), (uint32_t)y, 1, (uint32_t)height, r, g, b, a);
        return;
    }
    if (width - 2 * rx > 0) {
        drawRect((uint32_t)(x + rx), (uint32_t)y, (uint32_t)(width - 2 * rx), 1, r, g, b, a);
        drawRect((uint32_t)(x + rx), (uint32_t)(y + height - 1), (uint32_t)(width - 2 * rx), 1, r, g, b, a);
    }
    if (height - 2 * ry > 0) {
        drawRect((uint32_t)x, (uint32_t)(y + ry), 1, (uint32_t)(height - 2 * ry), r, g, b, a);
        drawRect((uint32_t)(x + width - 1), (uint32_t)(y + ry), 1, (uint32_t)(height - 2 * ry), r, g, b, a);
    }
    int64_t rx2 = (int64_t)(2 * rx) * (2 * rx), ry2 = (int64_t)(2 * ry) * (2 * ry), target = rx2 * ry2;
    int64_t norm = 2 * (int64_t)(2 * rx) * (int64_t)(2 * ry) * (int64_t)gfx_isqrt64((uint64_t)(rx2 + ry2));
    if (norm == 0) norm = 1;
    int64_t cxs[2] = { 2 * (x + rx) - 1, 2 * (x + width - rx) - 1 };
    int64_t cys[2] = { 2 * (y + ry) - 1, 2 * (y + height - ry) - 1 };
    for (int cyi = 0; cyi < 2; cyi++) {
        int ys = (cyi == 0) ? (y - 1) : (y + height - ry), ye = (cyi == 0) ? (y + ry - 1) : (y + height);
        for (int cxi = 0; cxi < 2; cxi++) {
            int xs = (cxi == 0) ? (x - 1) : (x + width - rx), xe = (cxi == 0) ? (x + rx - 1) : (x + width);
            for (int py = ys; py <= ye; py++) {
                int64_t dy = 2 * py - cys[cyi], dy2 = dy * dy * rx2;
                for (int px = xs; px <= xe; px++) {
                    int64_t dx = 2 * px - cxs[cxi], diff = dx * dx * ry2 + dy2 - target;
                    if (diff < 0) diff = -diff;
                    int64_t dist = (diff * 256) / norm;
                    if (dist < 256) {
                        uint8_t al = (uint8_t)(((256 - dist) * a) / 256);
                        if (al > 0) drawPoint((uint32_t)px, (uint32_t)py, r, g, b, al);
                    }
                }
            }
        }
    }
}

static inline void fillRoundedRect(int x, int y, int width, int height,
                                   int xRadius, int yRadius, int mode,
                                   uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (width <= 0 || height <= 0 || a == 0) return;
    int rx = xRadius, ry = yRadius;
    if (mode == QT_RELATIVE_SIZE) { rx = (width * xRadius) / 200; ry = (height * yRadius) / 200; }
    if (rx < 0) rx = 0;
    if (ry < 0) ry = 0;
    if (rx > width / 2) rx = width / 2;
    if (ry > height / 2) ry = height / 2;
    if (rx == 0 || ry == 0) { drawRect((uint32_t)x, (uint32_t)y, (uint32_t)width, (uint32_t)height, r, g, b, a); return; }
    if (height - 2 * ry > 0) drawRect((uint32_t)x, (uint32_t)(y + ry), (uint32_t)width, (uint32_t)(height - 2 * ry), r, g, b, a);
    if (width - 2 * rx > 0) {
        drawRect((uint32_t)(x + rx), (uint32_t)y, (uint32_t)(width - 2 * rx), (uint32_t)ry, r, g, b, a);
        drawRect((uint32_t)(x + rx), (uint32_t)(y + height - ry), (uint32_t)(width - 2 * rx), (uint32_t)ry, r, g, b, a);
    }
    int64_t rx2 = (int64_t)(2 * rx) * (2 * rx), ry2 = (int64_t)(2 * ry) * (2 * ry), target = rx2 * ry2;
    int64_t norm = 2 * (int64_t)(2 * rx) * (int64_t)(2 * ry) * (int64_t)gfx_isqrt64((uint64_t)(rx2 + ry2));
    if (norm == 0) norm = 1;
    int64_t cxs[2] = { 2 * (x + rx) - 1, 2 * (x + width - rx) - 1 };
    int64_t cys[2] = { 2 * (y + ry) - 1, 2 * (y + height - ry) - 1 };
    for (int cyi = 0; cyi < 2; cyi++) {
        int ys = (cyi == 0) ? (y - 1) : (y + height - ry), ye = (cyi == 0) ? (y + ry - 1) : (y + height);
        for (int cxi = 0; cxi < 2; cxi++) {
            int xs = (cxi == 0) ? (x - 1) : (x + width - rx), xe = (cxi == 0) ? (x + rx - 1) : (x + width);
            for (int py = ys; py <= ye; py++) {
                int64_t dy = 2 * py - cys[cyi], dy2 = dy * dy * rx2;
                for (int px = xs; px <= xe; px++) {
                    int64_t dx = 2 * px - cxs[cxi], val = dx * dx * ry2 + dy2;
                    if (val <= target) drawPoint((uint32_t)px, (uint32_t)py, r, g, b, a);
                    else if (val < target + norm) {
                        int64_t dist = ((val - target) * 256) / norm;
                        uint8_t al = (uint8_t)(((256 - dist) * a) / 256);
                        if (al > 0) drawPoint((uint32_t)px, (uint32_t)py, r, g, b, al);
                    }
                }
            }
        }
    }
}

static inline void drawArc(int x, int y, int width, int height,
                           int startAngle, int spanAngle,
                           uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (width <= 0 || height <= 0 || spanAngle == 0 || a == 0) return;
    int64_t rx = width, ry = height, cx = 2 * x + width - 1, cy = 2 * y + height - 1;
    int64_t rx2 = rx * rx, ry2 = ry * ry, target = rx2 * ry2;
    int64_t norm = 2 * rx * ry * (int64_t)gfx_isqrt64((uint64_t)(rx2 + ry2));
    if (norm == 0) norm = 1;
    for (int py = y - 1; py <= y + height; py++) {
        int64_t dy = 2 * py - cy, dy2 = dy * dy * rx2;
        for (int px = x - 1; px <= x + width; px++) {
            int64_t dx = 2 * px - cx, diff = dx * dx * ry2 + dy2 - target;
            if (diff < 0) diff = -diff;
            int64_t dist = (diff * 256) / norm;
            if (dist < 256 && gfx_angle_in_span(gfx_iatan2_16(dx, dy), startAngle, spanAngle)) {
                uint8_t al = (uint8_t)(((256 - dist) * a) / 256);
                if (al > 0) drawPoint((uint32_t)px, (uint32_t)py, r, g, b, al);
            }
        }
    }
}

static inline void drawPie(int x, int y, int width, int height,
                           int startAngle, int spanAngle,
                           uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (width <= 0 || height <= 0 || spanAngle == 0 || a == 0) return;
    int64_t rx = width, ry = height, cx = 2 * x + width - 1, cy = 2 * y + height - 1;
    int64_t rx2 = rx * rx, ry2 = ry * ry, target = rx2 * ry2;
    int64_t norm = 2 * rx * ry * (int64_t)gfx_isqrt64((uint64_t)(rx2 + ry2));
    if (norm == 0) norm = 1;
    for (int py = y - 1; py <= y + height; py++) {
        int64_t dy = 2 * py - cy, dy2 = dy * dy * rx2;
        for (int px = x - 1; px <= x + width; px++) {
            int64_t dx = 2 * px - cx, val = dx * dx * ry2 + dy2;
            if (val <= target + norm && gfx_angle_in_span(gfx_iatan2_16(dx, dy), startAngle, spanAngle)) {
                uint8_t al = a;
                if (val > target) al = (uint8_t)(((256 - ((val - target) * 256) / norm) * a) / 256);
                if (al > 0) drawPoint((uint32_t)px, (uint32_t)py, r, g, b, al);
            }
        }
    }
    if (spanAngle < 5760 && spanAngle > -5760) {
        int endAngle = startAngle + spanAngle, x0 = (int)(cx >> 1), y0 = (int)(cy >> 1);
        drawLine(x0, y0, x0 + (int)(((int64_t)(width / 2) * gfx_icos16(startAngle)) >> 16), y0 - (int)(((int64_t)(height / 2) * gfx_isin16(startAngle)) >> 16), r, g, b, a);
        drawLine(x0, y0, x0 + (int)(((int64_t)(width / 2) * gfx_icos16(endAngle)) >> 16), y0 - (int)(((int64_t)(height / 2) * gfx_isin16(endAngle)) >> 16), r, g, b, a);
    }
}

static inline void drawChord(int x, int y, int width, int height,
                             int startAngle, int spanAngle,
                             uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (width <= 0 || height <= 0 || spanAngle == 0 || a == 0) return;
    int64_t rx = width, ry = height, cx = 2 * x + width - 1, cy = 2 * y + height - 1;
    int64_t rx2 = rx * rx, ry2 = ry * ry, target = rx2 * ry2;
    int64_t norm = 2 * rx * ry * (int64_t)gfx_isqrt64((uint64_t)(rx2 + ry2));
    if (norm == 0) norm = 1;
    int endAngle = startAngle + spanAngle;
    int64_t px1 = cx + (((int64_t)width * gfx_icos16(startAngle)) >> 16), py1 = cy - (((int64_t)height * gfx_isin16(startAngle)) >> 16);
    int64_t px2 = cx + (((int64_t)width * gfx_icos16(endAngle)) >> 16), py2 = cy - (((int64_t)height * gfx_isin16(endAngle)) >> 16);
    int64_t ldx = px2 - px1, ldy = py2 - py1, line_len = (int64_t)gfx_isqrt64((uint64_t)(ldx * ldx + ldy * ldy));
    if (line_len == 0) line_len = 1;
    int midAngle = startAngle + spanAngle / 2;
    int64_t mx = cx + (((int64_t)width * gfx_icos16(midAngle)) >> 16), my = cy - (((int64_t)height * gfx_isin16(midAngle)) >> 16);
    int sign = (ldx * (my - py1) - ldy * (mx - px1) >= 0) ? 1 : -1;
    for (int py = y - 1; py <= y + height; py++) {
        int64_t dy = 2 * py - cy, dy2 = dy * dy * rx2;
        for (int px = x - 1; px <= x + width; px++) {
            int64_t dx = 2 * px - cx, val = dx * dx * ry2 + dy2;
            if (val <= target + norm) {
                int64_t cross = sign * (ldx * (2 * py - py1) - ldy * (2 * px - px1));
                if (cross >= -2 * line_len) {
                    uint8_t al = a;
                    if (val > target) al = (uint8_t)(((256 - ((val - target) * 256) / norm) * al) / 256);
                    if (cross < 0) {
                        int64_t ldist = (-cross * 256) / (2 * line_len);
                        al = (ldist >= 256) ? 0 : (uint8_t)(((256 - ldist) * al) / 256);
                    }
                    if (al > 0) drawPoint((uint32_t)px, (uint32_t)py, r, g, b, al);
                }
            }
        }
    }
}

static inline void draw_taskbar(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t rad,
                                uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    fillRoundedRect((int)x, (int)y, (int)w, (int)h, (int)rad, (int)rad, QT_ABSOLUTE_SIZE, r, g, b, a);
}

static inline void drawChar(char c, int32_t start_x, int32_t start_y,
                            uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    GlyphMetrics glyph = get_glyph_metrics(c);
    if (glyph.width == 0 || glyph.rows == 0 || !font_bitmaps) return;
    int32_t gx = start_x + glyph.bitmap_left;
    int32_t gy = start_y - glyph.bitmap_top;
    if (gx + glyph.width <= 0 || gx >= 1920 || gy + glyph.rows <= 0 || gy >= 1080) return;
    for (int row = 0; row < glyph.rows; row++) {
        int32_t py = gy + row;
        if (py < 0 || py >= 1080) continue;
        for (int col = 0; col < glyph.width; col++) {
            int32_t px = gx + col;
            if (px < 0 || px >= 1920) continue;
            uint32_t idx = glyph.pixel_offset + (uint32_t)(row * glyph.width + col);
            if (idx >= font_hdr->bitmap_size) continue;
            uint8_t alpha = font_bitmaps[idx];
            if (alpha > 0) {
                uint8_t fa = (uint8_t)(((uint32_t)alpha * (uint32_t)a) / 255);
                if (fa > 0) drawPoint((uint32_t)px, (uint32_t)py, r, g, b, fa);
            }
        }
    }
}

static inline void drawText(const char* str, int32_t start_x, int32_t start_y,
                            uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (!str) return;
    int32_t cx = start_x;
    for (int i = 0; str[i] != '\0'; i++) {
        drawChar(str[i], cx, start_y, r, g, b, a);
        cx += get_glyph_metrics(str[i]).advance_x;
    }
}

static inline uint32_t measureText(const char* str) {
    if (!str) return 0;
    uint32_t w = 0;
    for (int i = 0; str[i] != '\0'; i++) w += get_glyph_metrics(str[i]).advance_x;
    return w;
}
