#pragma once
#include <stdint.h>
#include <stddef.h>

/* =========================================================================
 * Pillarix Freestanding TrueType (.ttf) Parser & Anti-Aliased Rasterizer
 * Supports: head, maxp, hhea, hmtx, cmap (fmt 4 & 12), loca, glyf (simple+compound)
 * ========================================================================= */

#define TTF_MAX_POINTS   512
#define TTF_MAX_CONTOURS 32
#define TTF_MAX_EDGES    1024
#define TTF_CACHE_SLOTS  192
#define TTF_ATLAS_BYTES  (256 * 1024)

typedef struct {
    const uint8_t* data;
    uint32_t size;

    uint32_t off_head, off_maxp, off_hhea, off_hmtx;
    uint32_t off_cmap, off_loca, off_glyf;

    uint16_t units_per_em;
    int16_t  index_to_loc_fmt;
    uint16_t num_glyphs;
    uint16_t num_hmetrics;
    int16_t  ascent, descent, line_gap;

    uint32_t cmap_subtable;
    uint16_t cmap_format;
} TtfFont;

typedef struct {
    uint32_t codepoint;
    uint16_t px_size;
    int16_t  width;
    int16_t  height;
    int16_t  bearing_x;
    int16_t  bearing_y;
    int16_t  advance;
    uint32_t atlas_off;
    uint32_t stamp;
    uint8_t  valid;
} TtfGlyph;

typedef struct {
    int32_t x, y;
    uint8_t on_curve;
} TtfPt;

typedef struct {
    int32_t x0, y0, x1, y1;
    int8_t  dir;
} TtfEdge;

typedef struct {
    TtfGlyph cache[TTF_CACHE_SLOTS];
    uint8_t  atlas[TTF_ATLAS_BYTES];
    uint32_t atlas_used;
    uint32_t stamp_seq;
} TtfContext;

static inline uint16_t _ttf_u16(const uint8_t* p) {
    return ((uint16_t)p[0] << 8) | p[1];
}
static inline int16_t _ttf_i16(const uint8_t* p) {
    return (int16_t)_ttf_u16(p);
}
static inline uint32_t _ttf_u32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
static inline uint32_t _ttf_tag(const char* s) {
    return ((uint32_t)(uint8_t)s[0] << 24) | ((uint32_t)(uint8_t)s[1] << 16) |
           ((uint32_t)(uint8_t)s[2] << 8) | (uint8_t)s[3];
}

static inline void ttf_ctx_init(TtfContext* ctx) {
    ctx->atlas_used = 0;
    ctx->stamp_seq = 1;
    for (int i = 0; i < TTF_CACHE_SLOTS; i++) ctx->cache[i].valid = 0;
}

static inline void ttf_ctx_flush(TtfContext* ctx) {
    ctx->atlas_used = 0;
    for (int i = 0; i < TTF_CACHE_SLOTS; i++) ctx->cache[i].valid = 0;
}

static inline int ttf_init(TtfFont* f, const uint8_t* data, uint32_t size) {
    if (!f || !data || size < 12) return -1;
    f->data = data;
    f->size = size;
    f->off_head = f->off_maxp = f->off_hhea = f->off_hmtx = 0;
    f->off_cmap = f->off_loca = f->off_glyf = 0;

    uint16_t num_tables = _ttf_u16(data + 4);
    if (12u + (uint32_t)num_tables * 16u > size) return -2;

    for (uint16_t i = 0; i < num_tables; i++) {
        const uint8_t* rec = data + 12 + i * 16;
        uint32_t tag = _ttf_u32(rec);
        uint32_t off = _ttf_u32(rec + 8);
        if (off >= size) continue;
        if (tag == _ttf_tag("head")) f->off_head = off;
        else if (tag == _ttf_tag("maxp")) f->off_maxp = off;
        else if (tag == _ttf_tag("hhea")) f->off_hhea = off;
        else if (tag == _ttf_tag("hmtx")) f->off_hmtx = off;
        else if (tag == _ttf_tag("cmap")) f->off_cmap = off;
        else if (tag == _ttf_tag("loca")) f->off_loca = off;
        else if (tag == _ttf_tag("glyf")) f->off_glyf = off;
    }

    if (!f->off_head || !f->off_maxp || !f->off_hhea || !f->off_hmtx ||
        !f->off_cmap || !f->off_loca || !f->off_glyf) return -3;

    f->units_per_em     = _ttf_u16(data + f->off_head + 18);
    f->index_to_loc_fmt = _ttf_i16(data + f->off_head + 50);
    f->num_glyphs       = _ttf_u16(data + f->off_maxp + 4);
    f->ascent           = _ttf_i16(data + f->off_hhea + 4);
    f->descent          = _ttf_i16(data + f->off_hhea + 6);
    f->line_gap         = _ttf_i16(data + f->off_hhea + 8);
    f->num_hmetrics     = _ttf_u16(data + f->off_hhea + 34);
    if (f->units_per_em == 0) return -4;

    /* Выбор лучшей cmap подтаблицы (Unicode 3/10, 3/1, 0/3) */
    uint16_t nsub = _ttf_u16(data + f->off_cmap + 2);
    f->cmap_subtable = 0;
    f->cmap_format = 0;
    for (uint16_t i = 0; i < nsub; i++) {
        const uint8_t* e = data + f->off_cmap + 4 + i * 8;
        if ((uint32_t)(e - data) + 8 > size) break;
        uint16_t plat = _ttf_u16(e);
        uint16_t enc  = _ttf_u16(e + 2);
        uint32_t sub  = f->off_cmap + _ttf_u32(e + 4);
        if (sub + 4 > size) continue;
        uint16_t fmt = _ttf_u16(data + sub);
        if ((plat == 3 && enc == 10 && fmt == 12) ||
            (plat == 3 && enc == 1 && fmt == 4) ||
            (plat == 0 && (fmt == 4 || fmt == 12))) {
            f->cmap_subtable = sub;
            f->cmap_format = fmt;
            if (fmt == 12) break;
        }
    }
    return f->cmap_subtable ? 0 : -5;
}

static inline uint16_t ttf_glyph_index(const TtfFont* f, uint32_t cp) {
    const uint8_t* sub = f->data + f->cmap_subtable;
    if (f->cmap_format == 12) {
        uint32_t ngroups = _ttf_u32(sub + 12);
        for (uint32_t i = 0; i < ngroups; i++) {
            const uint8_t* g = sub + 16 + i * 12;
            uint32_t sc = _ttf_u32(g), ec = _ttf_u32(g + 4), sg = _ttf_u32(g + 8);
            if (cp >= sc && cp <= ec) return (uint16_t)(sg + (cp - sc));
        }
        return 0;
    }
    if (f->cmap_format == 4 && cp <= 0xFFFF) {
        uint16_t seg_cnt = _ttf_u16(sub + 6) >> 1;
        const uint8_t* ends   = sub + 14;
        const uint8_t* starts = ends + seg_cnt * 2 + 2;
        const uint8_t* deltas = starts + seg_cnt * 2;
        const uint8_t* ranges = deltas + seg_cnt * 2;
        for (uint16_t i = 0; i < seg_cnt; i++) {
            uint16_t ec = _ttf_u16(ends + i * 2);
            if (cp > ec) continue;
            uint16_t sc = _ttf_u16(starts + i * 2);
            if (cp < sc) return 0;
            uint16_t ro = _ttf_u16(ranges + i * 2);
            if (ro == 0) return (uint16_t)(cp + _ttf_i16(deltas + i * 2));
            const uint8_t* addr = ranges + i * 2 + ro + (cp - sc) * 2;
            if ((uint32_t)(addr - f->data) + 2 > f->size) return 0;
            uint16_t gid = _ttf_u16(addr);
            return gid ? (uint16_t)(gid + _ttf_i16(deltas + i * 2)) : 0;
        }
    }
    return 0;
}

static inline void ttf_get_hmtx(const TtfFont* f, uint16_t gid, int32_t* adv, int32_t* lsb) {
    uint16_t idx = (gid < f->num_hmetrics) ? gid : (f->num_hmetrics - 1);
    const uint8_t* p = f->data + f->off_hmtx + (uint32_t)idx * 4;
    *adv = _ttf_u16(p);
    if (gid < f->num_hmetrics) *lsb = _ttf_i16(p + 2);
    else *lsb = _ttf_i16(f->data + f->off_hmtx + (uint32_t)f->num_hmetrics * 4 + (uint32_t)(gid - f->num_hmetrics) * 2);
}

static inline uint32_t ttf_glyph_offset(const TtfFont* f, uint16_t gid, uint32_t* out_len) {
    if (gid >= f->num_glyphs) { *out_len = 0; return 0; }
    uint32_t o0, o1;
    if (f->index_to_loc_fmt == 0) {
        o0 = (uint32_t)_ttf_u16(f->data + f->off_loca + gid * 2) * 2u;
        o1 = (uint32_t)_ttf_u16(f->data + f->off_loca + (gid + 1) * 2) * 2u;
    } else {
        o0 = _ttf_u32(f->data + f->off_loca + gid * 4);
        o1 = _ttf_u32(f->data + f->off_loca + (gid + 1) * 4);
    }
    *out_len = (o1 > o0) ? (o1 - o0) : 0;
    return f->off_glyf + o0;
}

static inline void _ttf_add_edge(TtfEdge* edges, int* nedge, int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
    if (y0 == y1 || *nedge >= TTF_MAX_EDGES) return;
    TtfEdge* e = &edges[(*nedge)++];
    if (y0 < y1) { e->x0 = x0; e->y0 = y0; e->x1 = x1; e->y1 = y1; e->dir = 1; }
    else         { e->x0 = x1; e->y0 = y1; e->x1 = x0; e->y1 = y0; e->dir = -1; }
}

static inline void _ttf_flatten_quad(TtfEdge* edges, int* nedge,
                                     int32_t x0, int32_t y0,
                                     int32_t cx, int32_t cy,
                                     int32_t x1, int32_t y1) {
    const int STEPS = 5;
    int32_t px = x0, py = y0;
    for (int s = 1; s <= STEPS; s++) {
        int32_t t = s;
        int32_t u = STEPS - s;
        int32_t nx = (u * u * x0 + 2 * u * t * cx + t * t * x1) / (STEPS * STEPS);
        int32_t ny = (u * u * y0 + 2 * u * t * cy + t * t * y1) / (STEPS * STEPS);
        _ttf_add_edge(edges, nedge, px, py, nx, ny);
        px = nx; py = ny;
    }
}

static inline int _ttf_load_simple_edges(const TtfFont* f, uint16_t gid,
                                         int32_t scale_num, int32_t scale_den,
                                         int32_t ox, int32_t oy,
                                         TtfEdge* edges, int* nedge) {
    uint32_t glen = 0;
    uint32_t goff = ttf_glyph_offset(f, gid, &glen);
    if (glen < 10 || goff + glen > f->size) return 0;

    const uint8_t* g = f->data + goff;
    int16_t nc = _ttf_i16(g);
    if (nc <= 0 || nc > TTF_MAX_CONTOURS) return 0;

    uint16_t end_pts[TTF_MAX_CONTOURS];
    for (int i = 0; i < nc; i++) end_pts[i] = _ttf_u16(g + 10 + i * 2);
    int npts = end_pts[nc - 1] + 1;
    if (npts <= 0 || npts > TTF_MAX_POINTS) return 0;

    uint16_t ins_len = _ttf_u16(g + 10 + nc * 2);
    const uint8_t* p = g + 12 + nc * 2 + ins_len;
    const uint8_t* gend = g + glen;

    uint8_t flags[TTF_MAX_POINTS];
    for (int i = 0; i < npts && p < gend; ) {
        uint8_t fl = *p++;
        flags[i++] = fl;
        if (fl & 8) {
            uint8_t rep = (p < gend) ? *p++ : 0;
            while (rep-- > 0 && i < npts) flags[i++] = fl;
        }
    }

    TtfPt pts[TTF_MAX_POINTS];
    int32_t x = 0;
    for (int i = 0; i < npts; i++) {
        uint8_t fl = flags[i];
        if (fl & 2) {
            int32_t d = (p < gend) ? *p++ : 0;
            x += (fl & 16) ? d : -d;
        } else if (!(fl & 16)) {
            x += (p + 1 < gend) ? _ttf_i16(p) : 0;
            p += 2;
        }
        pts[i].x = ((x * scale_num) / scale_den) + ox;
        pts[i].on_curve = (fl & 1) ? 1 : 0;
    }

    int32_t y = 0;
    for (int i = 0; i < npts; i++) {
        uint8_t fl = flags[i];
        if (fl & 4) {
            int32_t d = (p < gend) ? *p++ : 0;
            y += (fl & 32) ? d : -d;
        } else if (!(fl & 32)) {
            y += (p + 1 < gend) ? _ttf_i16(p) : 0;
            p += 2;
        }
        pts[i].y = -((y * scale_num) / scale_den) + oy;
    }

    int start = 0;
    for (int c = 0; c < nc; c++) {
        int end = end_pts[c];
        int cnt = end - start + 1;
        if (cnt < 2) { start = end + 1; continue; }

        /* Находим первую on-curve точку или стартовую середину */
        TtfPt p0 = pts[start];
        int idx0 = start;
        if (!p0.on_curve) {
            if (pts[end].on_curve) { p0 = pts[end]; }
            else {
                p0.x = (pts[end].x + pts[start].x) >> 1;
                p0.y = (pts[end].y + pts[start].y) >> 1;
                p0.on_curve = 1;
            }
        } else {
            idx0 = start + 1;
        }

        int32_t cx = p0.x, cy = p0.y;
        for (int step = 0; step < cnt; step++) {
            int cur_i = start + ((idx0 - start + step) % cnt);
            TtfPt pt = pts[cur_i];
            if (pt.on_curve) {
                _ttf_add_edge(edges, nedge, cx, cy, pt.x, pt.y);
                cx = pt.x; cy = pt.y;
            } else {
                int nxt_i = start + ((cur_i - start + 1) % cnt);
                TtfPt nxt = pts[nxt_i];
                if (nxt.on_curve) {
                    _ttf_flatten_quad(edges, nedge, cx, cy, pt.x, pt.y, nxt.x, nxt.y);
                    cx = nxt.x; cy = nxt.y;
                    step++;
                } else {
                    int32_t mx = (pt.x + nxt.x) >> 1;
                    int32_t my = (pt.y + nxt.y) >> 1;
                    _ttf_flatten_quad(edges, nedge, cx, cy, pt.x, pt.y, mx, my);
                    cx = mx; cy = my;
                }
            }
        }
        if (cx != p0.x || cy != p0.y) _ttf_add_edge(edges, nedge, cx, cy, p0.x, p0.y);
        start = end + 1;
    }
    return 1;
}

static inline const TtfGlyph* ttf_get_glyph(const TtfFont* f, TtfContext* ctx, uint32_t cp, uint16_t px_size) {
    if (!f || !ctx || px_size < 6) return 0;

    int free_idx = -1, lru_idx = 0;
    uint32_t min_stamp = 0xFFFFFFFFu;
    for (int i = 0; i < TTF_CACHE_SLOTS; i++) {
        if (ctx->cache[i].valid && ctx->cache[i].codepoint == cp && ctx->cache[i].px_size == px_size) {
            ctx->cache[i].stamp = ++ctx->stamp_seq;
            return &ctx->cache[i];
        }
        if (!ctx->cache[i].valid && free_idx < 0) free_idx = i;
        if (ctx->cache[i].stamp < min_stamp) { min_stamp = ctx->cache[i].stamp; lru_idx = i; }
    }

    int slot = (free_idx >= 0) ? free_idx : lru_idx;
    uint16_t gid = ttf_glyph_index(f, cp);
    int32_t adv_u = 0, lsb_u = 0;
    ttf_get_hmtx(f, gid, &adv_u, &lsb_u);

    int32_t adv_px = (adv_u * (int32_t)px_size + (f->units_per_em >> 1)) / (int32_t)f->units_per_em;
    if (adv_px < 1) adv_px = px_size >> 1;

    uint32_t glen = 0;
    uint32_t goff = ttf_glyph_offset(f, gid, &glen);
    if (glen < 10 || goff + glen > f->size) {
        TtfGlyph* g = &ctx->cache[slot];
        g->valid = 1; g->codepoint = cp; g->px_size = px_size;
        g->width = 0; g->height = 0; g->bearing_x = 0; g->bearing_y = 0;
        g->advance = (int16_t)adv_px; g->atlas_off = 0; g->stamp = ++ctx->stamp_seq;
        return g;
    }

    const uint8_t* gd = f->data + goff;
    int16_t xMin = _ttf_i16(gd + 2), yMin = _ttf_i16(gd + 4);
    int16_t xMax = _ttf_i16(gd + 6), yMax = _ttf_i16(gd + 8);

    const int SUB = 4; /* 4x4 антиалиасинг */
    int32_t bx0 = (xMin * (int32_t)px_size) / (int32_t)f->units_per_em - 1;
    int32_t bx1 = (xMax * (int32_t)px_size + f->units_per_em - 1) / (int32_t)f->units_per_em + 1;
    int32_t by0 = (-yMax * (int32_t)px_size) / (int32_t)f->units_per_em - 1;
    int32_t by1 = (-yMin * (int32_t)px_size + f->units_per_em - 1) / (int32_t)f->units_per_em + 1;

    int32_t w = bx1 - bx0;
    int32_t h = by1 - by0;
    if (w <= 0 || h <= 0 || w > 96 || h > 96) { w = 0; h = 0; }

    uint32_t need = (uint32_t)(w * h);
    if (ctx->atlas_used + need > TTF_ATLAS_BYTES) ttf_ctx_flush(ctx);

    TtfEdge edges[TTF_MAX_EDGES];
    int nedge = 0;
    int32_t snum = (int32_t)px_size * SUB;
    int32_t sden = (int32_t)f->units_per_em;
    _ttf_load_simple_edges(f, gid, snum, sden, -bx0 * SUB, -by0 * SUB, edges, &nedge);

    uint32_t off = ctx->atlas_used;
    uint8_t* bmp = ctx->atlas + off;
    ctx->atlas_used += need;

    for (int32_t py = 0; py < h; py++) {
        for (int32_t px = 0; px < w; px++) {
            int cov = 0;
            for (int sy = 0; sy < SUB; sy++) {
                int32_t scan_y = py * SUB + sy;
                int32_t xs[64];
                int8_t  ds[64];
                int nx = 0;
                for (int e = 0; e < nedge && nx < 64; e++) {
                    if (scan_y >= edges[e].y0 && scan_y < edges[e].y1) {
                        int32_t dy = edges[e].y1 - edges[e].y0;
                        int32_t ix = edges[e].x0 + ((edges[e].x1 - edges[e].x0) * (scan_y - edges[e].y0)) / dy;
                        xs[nx] = ix; ds[nx] = edges[e].dir; nx++;
                    }
                }
                for (int a = 1; a < nx; a++) {
                    int32_t kx = xs[a]; int8_t kd = ds[a]; int b = a - 1;
                    while (b >= 0 && xs[b] > kx) { xs[b + 1] = xs[b]; ds[b + 1] = ds[b]; b--; }
                    xs[b + 1] = kx; ds[b + 1] = kd;
                }
                for (int sx = 0; sx < SUB; sx++) {
                    int32_t cx = px * SUB + sx;
                    int wind = 0;
                    for (int k = 0; k < nx && xs[k] <= cx; k++) wind += ds[k];
                    if (wind != 0) cov++;
                }
            }
            bmp[py * w + px] = (uint8_t)((cov * 255) / (SUB * SUB));
        }
    }

    TtfGlyph* g = &ctx->cache[slot];
    g->valid = 1;
    g->codepoint = cp;
    g->px_size = px_size;
    g->width = (int16_t)w;
    g->height = (int16_t)h;
    g->bearing_x = (int16_t)bx0;
    g->bearing_y = (int16_t)(-by0);
    g->advance = (int16_t)adv_px;
    g->atlas_off = off;
    g->stamp = ++ctx->stamp_seq;
    return g;
}
