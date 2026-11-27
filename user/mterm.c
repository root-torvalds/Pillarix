#include "gfx.h"
#include "posix.h"
#include "ttf.h"
#include "de/de_ipc.h"

/* =========================================================================
 * mterm — Kitty-Style Terminal Emulator for Pillarix OS
 * Renders via Per-Window SHM Pixel Surface inside DE or directly to FB
 * ========================================================================= */

PX_ICON("term");

#define TERM_MAX_TABS   4
#define TERM_MAX_COLS   180
#define TERM_MAX_ROWS   60
#define TERM_SCROLLBACK 128
#define TTF_FILE_MAX    (2 * 1024 * 1024)
#define SURF_MAX_W      1920
#define SURF_MAX_H      1080

typedef struct { uint8_t r, g, b; } Rgb;

typedef struct {
    char name[16];
    Rgb bg, fg, bar_bg, tab_active, tab_inactive, accent, cursor, sel_bg;
} TermTheme;

static const TermTheme g_themes[4] = {
    { "Catppuccin", {24, 24, 37}, {205, 214, 244}, {17, 17, 27}, {49, 50, 68}, {24, 24, 37}, {137, 180, 250}, {245, 224, 220}, {69, 71, 90} },
    { "TokyoNight", {26, 27, 38}, {192, 202, 245}, {22, 22, 30}, {41, 46, 66}, {26, 27, 38}, {122, 162, 247}, {192, 202, 245}, {51, 70, 124} },
    { "Dracula",    {40, 42, 54}, {248, 248, 242}, {33, 34, 44}, {68, 71, 90}, {40, 42, 54}, {189, 147, 249}, {248, 248, 242}, {68, 71, 90} },
    { "Pillarix",   {14, 17, 23}, {230, 237, 243}, {10, 12, 16}, {33, 38, 45}, {14, 17, 23}, {56, 189, 248},  {56, 189, 248},  {38, 79, 120} }
};

typedef struct __attribute__((packed)) {
    uint16_t ch;
    Rgb fg, bg;
    uint8_t flags; /* 1=bold, 2=underline, 4=inverse */
} TermCell;

typedef struct {
    int active;
    char title[32];
    int child_tid;

    TermCell grid[TERM_SCROLLBACK + TERM_MAX_ROWS][TERM_MAX_COLS];
    int cur_x, cur_y;
    int scroll_top;
    int view_off;
    int cols, rows;

    Rgb cur_fg, cur_bg;
    uint8_t cur_flags;

    int esc_state;
    char esc_buf[48];
    int esc_len;

    int sel_active;
    int sel_sx, sel_sy, sel_ex, sel_ey;
} TermTab;

static TermTab      g_tabs[TERM_MAX_TABS];
static int          g_cur_tab = 0;
static int          g_theme_idx = 0;
static int          g_font_px = 16;
static int          g_cell_w = 9;
static int          g_cell_h = 20;
static int          g_has_ttf = 0;
static uint8_t      g_ttf_buf[TTF_FILE_MAX];
static TtfFont      g_ttf_font;
static TtfContext   g_ttf_ctx;
static char         g_clipboard[512];
static int          g_clip_len = 0;
static int          g_dirty = 1;
static int          g_cursor_on = 1;
static uint64_t     g_blink_tick = 0;
static DeWindowIpc* g_ipc = 0;
static uint32_t*    g_surface = 0;
static int          g_surf_id = -1;

static int          g_shift = 0, g_ctrl = 0, g_alt = 0;

static const char k_norm[128] = {
    [0x02]='1',[0x03]='2',[0x04]='3',[0x05]='4',[0x06]='5',[0x07]='6',[0x08]='7',[0x09]='8',[0x0A]='9',[0x0B]='0',
    [0x0C]='-',[0x0D]='=',[0x29]='`',[0x1A]='[',[0x1B]=']',[0x27]=';',[0x28]='\'',[0x33]=',',[0x34]='.',[0x35]='/',
    [0x2B]='\\',[0x1E]='a',[0x30]='b',[0x2E]='c',[0x20]='d',[0x12]='e',[0x21]='f',[0x22]='g',[0x23]='h',[0x17]='i',
    [0x24]='j',[0x25]='k',[0x26]='l',[0x32]='m',[0x31]='n',[0x18]='o',[0x19]='p',[0x10]='q',[0x13]='r',[0x1F]='s',
    [0x14]='t',[0x16]='u',[0x2F]='v',[0x11]='w',[0x2D]='x',[0x15]='y',[0x2C]='z',[0x39]=' '
};
static const char k_shft[128] = {
    [0x02]='!',[0x03]='@',[0x04]='#',[0x05]='$',[0x06]='%',[0x07]='^',[0x08]='&',[0x09]='*',[0x0A]='(',[0x0B]=')',
    [0x0C]='_',[0x0D]='+',[0x29]='~',[0x1A]='{',[0x1B]='}',[0x27]=':',[0x28]='"',[0x33]='<',[0x34]='>',[0x35]='?',
    [0x2B]='|',[0x1E]='A',[0x30]='B',[0x2E]='C',[0x20]='D',[0x12]='E',[0x21]='F',[0x22]='G',[0x23]='H',[0x17]='I',
    [0x24]='J',[0x25]='K',[0x26]='L',[0x32]='M',[0x31]='N',[0x18]='O',[0x19]='P',[0x10]='Q',[0x13]='R',[0x1F]='S',
    [0x14]='T',[0x16]='U',[0x2F]='V',[0x11]='W',[0x2D]='X',[0x15]='Y',[0x2C]='Z',[0x39]=' '
};

static void t_strcpy(char* d, const char* s, int max) {
    int i = 0; while (s && s[i] && i < max - 1) { d[i] = s[i]; i++; } d[i] = '\0';
}

static Rgb ansi_256(int idx) {
    static const Rgb base16[16] = {
        {30,30,46}, {243,139,168}, {166,227,161}, {249,226,175},
        {137,180,250}, {203,166,247}, {148,226,213}, {205,214,244},
        {88,91,112}, {243,139,168}, {166,227,161}, {249,226,175},
        {137,180,250}, {245,194,231}, {148,226,213}, {255,255,255}
    };
    if (idx < 16) return base16[idx];
    if (idx < 232) {
        int c = idx - 16;
        int r = (c / 36) ? ((c / 36) * 40 + 55) : 0;
        int g = ((c / 6) % 6) ? (((c / 6) % 6) * 40 + 55) : 0;
        int b = (c % 6) ? ((c % 6) * 40 + 55) : 0;
        return (Rgb){(uint8_t)r, (uint8_t)g, (uint8_t)b};
    }
    uint8_t v = (uint8_t)(8 + (idx - 232) * 10);
    return (Rgb){v, v, v};
}

static void recalc_metrics(void) {
    int win_w = g_ipc ? g_ipc->win_w : 1920;
    int win_h = g_ipc ? g_ipc->win_h : 1080;
    if (win_w < 200) win_w = 800;
    if (win_h < 150) win_h = 460;

    if (g_has_ttf) {
        const TtfGlyph* m = ttf_get_glyph(&g_ttf_font, &g_ttf_ctx, 'M', (uint16_t)g_font_px);
        g_cell_w = (m && m->advance > 0) ? m->advance : (g_font_px * 6 / 10);
        g_cell_h = g_font_px + 6;
    } else {
        g_cell_w = 9;
        g_cell_h = 20;
    }
    int cols = (win_w - 20) / g_cell_w;
    int rows = (win_h - 46) / g_cell_h;
    if (cols > TERM_MAX_COLS) cols = TERM_MAX_COLS;
    if (rows > TERM_MAX_ROWS) rows = TERM_MAX_ROWS;
    if (cols < 20) cols = 20;
    if (rows < 6) rows = 6;
    for (int t = 0; t < TERM_MAX_TABS; t++) {
        if (g_tabs[t].active) {
            g_tabs[t].cols = cols;
            g_tabs[t].rows = rows;
        }
    }
}

static void clear_row(TermTab* t, int abs_row) {
    const TermTheme* th = &g_themes[g_theme_idx];
    for (int x = 0; x < TERM_MAX_COLS; x++) {
        t->grid[abs_row][x].ch = ' ';
        t->grid[abs_row][x].fg = th->fg;
        t->grid[abs_row][x].bg = th->bg;
        t->grid[abs_row][x].flags = 0;
    }
}

static void tab_newline(TermTab* t) {
    t->cur_x = 0;
    t->cur_y++;
    if (t->cur_y >= t->rows) {
        t->cur_y = t->rows - 1;
        if (t->scroll_top < TERM_SCROLLBACK) {
            t->scroll_top++;
        } else {
            for (int r = 0; r < TERM_SCROLLBACK + TERM_MAX_ROWS - 1; r++) {
                for (int c = 0; c < t->cols; c++) t->grid[r][c] = t->grid[r + 1][c];
            }
        }
        clear_row(t, t->scroll_top + t->rows - 1);
    }
}

static void tab_csi(TermTab* t, char cmd) {
    int nums[12] = {0}; int cnt = 0; int cur = 0; int has = 0;
    int i = 0;
    if (t->esc_len > 0 && t->esc_buf[0] == '?') return;
    while (i < t->esc_len) {
        char c = t->esc_buf[i++];
        if (c >= '0' && c <= '9') { cur = cur * 10 + (c - '0'); has = 1; }
        else if (c == ';') { if (cnt < 12) nums[cnt++] = has ? cur : 0; cur = 0; has = 0; }
    }
    if (has || cnt > 0) if (cnt < 12) nums[cnt++] = has ? cur : 0;

    const TermTheme* th = &g_themes[g_theme_idx];
    switch (cmd) {
        case 'A': t->cur_y -= (cnt && nums[0] > 0) ? nums[0] : 1; if (t->cur_y < 0) t->cur_y = 0; break;
        case 'B': t->cur_y += (cnt && nums[0] > 0) ? nums[0] : 1; if (t->cur_y >= t->rows) t->cur_y = t->rows - 1; break;
        case 'C': t->cur_x += (cnt && nums[0] > 0) ? nums[0] : 1; if (t->cur_x >= t->cols) t->cur_x = t->cols - 1; break;
        case 'D': t->cur_x -= (cnt && nums[0] > 0) ? nums[0] : 1; if (t->cur_x < 0) t->cur_x = 0; break;
        case 'G': t->cur_x = (cnt && nums[0] > 0) ? nums[0] - 1 : 0; if (t->cur_x >= t->cols) t->cur_x = t->cols - 1; break;
        case 'H': case 'f': {
            int r = (cnt >= 1 && nums[0] > 0) ? nums[0] - 1 : 0;
            int c = (cnt >= 2 && nums[1] > 0) ? nums[1] - 1 : 0;
            if (r >= t->rows) r = t->rows - 1;
            if (c >= t->cols) c = t->cols - 1;
            t->cur_y = r; t->cur_x = c;
            break;
        }
        case 'J': {
            int m = cnt ? nums[0] : 0;
            if (m == 2) {
                for (int r = 0; r < t->rows; r++) clear_row(t, t->scroll_top + r);
                t->cur_x = 0; t->cur_y = 0;
            }
            break;
        }
        case 'K': {
            int m = cnt ? nums[0] : 0;
            int ar = t->scroll_top + t->cur_y;
            int s = (m == 0) ? t->cur_x : 0;
            int e = (m == 1) ? t->cur_x + 1 : t->cols;
            for (int x = s; x < e; x++) {
                t->grid[ar][x].ch = ' '; t->grid[ar][x].fg = t->cur_fg; t->grid[ar][x].bg = t->cur_bg; t->grid[ar][x].flags = 0;
            }
            break;
        }
        case 'm': {
            if (cnt == 0) { t->cur_fg = th->fg; t->cur_bg = th->bg; t->cur_flags = 0; break; }
            for (int k = 0; k < cnt; k++) {
                int p = nums[k];
                if (p == 0) { t->cur_fg = th->fg; t->cur_bg = th->bg; t->cur_flags = 0; }
                else if (p == 1) t->cur_flags |= 1;
                else if (p == 4) t->cur_flags |= 2;
                else if (p == 7) t->cur_flags |= 4;
                else if (p == 27) t->cur_flags &= ~4;
                else if (p >= 30 && p <= 37) t->cur_fg = ansi_256(p - 30);
                else if (p == 39) t->cur_fg = th->fg;
                else if (p >= 40 && p <= 47) t->cur_bg = ansi_256(p - 40);
                else if (p == 49) t->cur_bg = th->bg;
                else if (p >= 90 && p <= 97) t->cur_fg = ansi_256(p - 90 + 8);
                else if (p >= 100 && p <= 107) t->cur_bg = ansi_256(p - 100 + 8);
                else if (p == 38 && k + 2 < cnt && nums[k + 1] == 5) { t->cur_fg = ansi_256(nums[k + 2]); k += 2; }
                else if (p == 48 && k + 2 < cnt && nums[k + 1] == 5) { t->cur_bg = ansi_256(nums[k + 2]); k += 2; }
                else if (p == 38 && k + 4 < cnt && nums[k + 1] == 2) {
                    t->cur_fg = (Rgb){(uint8_t)nums[k + 2], (uint8_t)nums[k + 3], (uint8_t)nums[k + 4]}; k += 4;
                } else if (p == 48 && k + 4 < cnt && nums[k + 1] == 2) {
                    t->cur_bg = (Rgb){(uint8_t)nums[k + 2], (uint8_t)nums[k + 3], (uint8_t)nums[k + 4]}; k += 4;
                }
            }
            break;
        }
    }
}

static void tab_feed(TermTab* t, const uint8_t* data, int n) {
    for (int i = 0; i < n; i++) {
        uint8_t b = data[i];
        if (t->esc_state == 1) {
            if (b == '[') { t->esc_state = 2; t->esc_len = 0; }
            else if (b == ']') { t->esc_state = 3; t->esc_len = 0; }
            else t->esc_state = 0;
            continue;
        }
        if (t->esc_state == 2) {
            if (b >= 0x40 && b <= 0x7E) { tab_csi(t, (char)b); t->esc_state = 0; }
            else if (t->esc_len < 46) t->esc_buf[t->esc_len++] = (char)b;
            continue;
        }
        if (t->esc_state == 3) {
            if (b == 0x07) {
                t->esc_buf[t->esc_len] = '\0';
                if (t->esc_buf[0] == '0' && t->esc_buf[1] == ';') t_strcpy(t->title, t->esc_buf + 2, 32);
                t->esc_state = 0;
            } else if (t->esc_len < 46) t->esc_buf[t->esc_len++] = (char)b;
            continue;
        }
        if (b == 0x1B) { t->esc_state = 1; continue; }
        if (b == '\r') { t->cur_x = 0; continue; }
        if (b == '\n') { tab_newline(t); continue; }
        if (b == '\b') { if (t->cur_x > 0) t->cur_x--; continue; }
        if (b == '\t') { t->cur_x = (t->cur_x + 8) & ~7; if (t->cur_x >= t->cols) t->cur_x = t->cols - 1; continue; }

        uint16_t cp = b;
        if ((b & 0xE0) == 0xC0 && i + 1 < n) { cp = (uint16_t)(((b & 0x1F) << 6) | (data[i + 1] & 0x3F)); i += 1; }
        else if ((b & 0xF0) == 0xE0 && i + 2 < n) { cp = (uint16_t)(((b & 0x0F) << 12) | ((data[i + 1] & 0x3F) << 6) | (data[i + 2] & 0x3F)); i += 2; }
        else if (b < 32) continue;

        int ar = t->scroll_top + t->cur_y;
        t->grid[ar][t->cur_x].ch = cp;
        t->grid[ar][t->cur_x].fg = t->cur_fg;
        t->grid[ar][t->cur_x].bg = t->cur_bg;
        t->grid[ar][t->cur_x].flags = t->cur_flags;
        t->cur_x++;
        if (t->cur_x >= t->cols) tab_newline(t);
    }
    g_dirty = 1;
}

static int create_tab(int idx) {
    TermTab* t = &g_tabs[idx];
    const TermTheme* th = &g_themes[g_theme_idx];
    t->active = 1;
    t_strcpy(t->title, "msh", 32);
    t->cur_x = 0; t->cur_y = 0; t->scroll_top = 0; t->view_off = 0;
    t->cur_fg = th->fg; t->cur_bg = th->bg; t->cur_flags = 0;
    t->esc_state = 0; t->sel_active = 0;
    t->cols = 80; t->rows = 24;
    for (int r = 0; r < TERM_SCROLLBACK + TERM_MAX_ROWS; r++) clear_row(t, r);

    sys_out_capture(1, 0, 0);
    t->child_tid = sys_spawn_args("/apps/core/msh", "--no-autostart");
    if (t->child_tid < 0) t->child_tid = sys_spawn_args("/msh", "--no-autostart");
    recalc_metrics();
    return idx;
}

/* ---- Универсальный рендер в любой RGB32 пиксельный буфер (Surface или FB) ---- */
static inline void surf_px(uint32_t* buf, int32_t sw, int32_t sh, int32_t x, int32_t y, Rgb c, uint8_t a) {
    if (x < 0 || x >= sw || y < 0 || y >= sh || a == 0) return;
    uint32_t idx = (uint32_t)(y * sw + x);
    if (a == 255) {
        buf[idx] = ((uint32_t)c.r << 16) | ((uint32_t)c.g << 8) | c.b;
        return;
    }
    uint32_t dst = buf[idx];
    uint8_t br = (uint8_t)((dst >> 16) & 0xFF);
    uint8_t bg = (uint8_t)((dst >> 8) & 0xFF);
    uint8_t bb = (uint8_t)(dst & 0xFF);
    uint8_t inv = (uint8_t)(255 - a);
    uint8_t rr = (uint8_t)(((uint32_t)c.r * a + (uint32_t)br * inv) >> 8);
    uint8_t rg = (uint8_t)(((uint32_t)c.g * a + (uint32_t)bg * inv) >> 8);
    uint8_t rb = (uint8_t)(((uint32_t)c.b * a + (uint32_t)bb * inv) >> 8);
    buf[idx] = ((uint32_t)rr << 16) | ((uint32_t)rg << 8) | rb;
}

static void surf_rect(uint32_t* buf, int32_t sw, int32_t sh, int32_t x, int32_t y, int32_t w, int32_t h, Rgb c, uint8_t a) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > sw) w = sw - x;
    if (y + h > sh) h = sh - y;
    if (w <= 0 || h <= 0) return;
    if (a == 255) {
        uint32_t col = ((uint32_t)c.r << 16) | ((uint32_t)c.g << 8) | c.b;
        for (int32_t py = y; py < y + h; py++) {
            uint32_t* row = buf + py * sw + x;
            for (int32_t px = 0; px < w; px++) row[px] = col;
        }
    } else {
        for (int32_t py = y; py < y + h; py++) {
            for (int32_t px = x; px < x + w; px++) surf_px(buf, sw, sh, px, py, c, a);
        }
    }
}

static int32_t surf_draw_char(uint32_t* buf, int32_t sw, int32_t sh, uint32_t cp, int32_t x, int32_t baseline_y, Rgb col, int px_sz) {
    if (g_has_ttf) {
        const TtfGlyph* g = ttf_get_glyph(&g_ttf_font, &g_ttf_ctx, cp, (uint16_t)px_sz);
        if (!g) return px_sz >> 1;
        const uint8_t* bmp = g_ttf_ctx.atlas + g->atlas_off;
        int32_t gx = x + g->bearing_x;
        int32_t gy = baseline_y - g->bearing_y;
        for (int r = 0; r < g->height; r++) {
            for (int c = 0; c < g->width; c++) {
                uint8_t a = bmp[r * g->width + c];
                if (a > 8) surf_px(buf, sw, sh, gx + c, gy + r, col, a);
            }
        }
        return g->advance;
    }
    return 9;
}

static void surf_draw_str(uint32_t* buf, int32_t sw, int32_t sh, const char* s, int32_t x, int32_t baseline_y, Rgb col, int px_sz) {
    for (int i = 0; s[i]; i++) {
        x += surf_draw_char(buf, sw, sh, (uint8_t)s[i], x, baseline_y, col, px_sz);
    }
}

static void render_to_surface(uint32_t* buf, int32_t sw, int32_t sh) {
    if (!buf || sw <= 0 || sh <= 0) return;
    const TermTheme* th = &g_themes[g_theme_idx];
    TermTab* t = &g_tabs[g_cur_tab];

    surf_rect(buf, sw, sh, 0, 0, sw, 32, th->bar_bg, 255);
    int32_t tx = 10;
    for (int i = 0; i < TERM_MAX_TABS; i++) {
        if (!g_tabs[i].active) continue;
        Rgb tbg = (i == g_cur_tab) ? th->tab_active : th->tab_inactive;
        surf_rect(buf, sw, sh, tx, 4, 132, 24, tbg, 255);
        if (i == g_cur_tab) surf_rect(buf, sw, sh, tx, 26, 132, 2, th->accent, 255);
        surf_draw_str(buf, sw, sh, g_tabs[i].title, tx + 12, 21, th->fg, 14);
        tx += 138;
    }
    if (sw > 220) {
        surf_draw_str(buf, sw, sh, th->name, sw - 155, 21, th->accent, 13);
        surf_draw_str(buf, sw, sh, g_has_ttf ? "TTF" : "BIN", sw - 46, 21, th->fg, 13);
    }

    surf_rect(buf, sw, sh, 0, 32, sw, sh - 32, th->bg, 255);

    int base_row = t->scroll_top - t->view_off;
    if (base_row < 0) base_row = 0;

    for (int r = 0; r < t->rows; r++) {
        int ar = base_row + r;
        int32_t py = 38 + r * g_cell_h;
        if (py + g_cell_h > sh) break;
        int32_t baseline = py + g_cell_h - 5;

        for (int c = 0; c < t->cols; c++) {
            TermCell* cell = &t->grid[ar][c];
            int32_t px = 10 + c * g_cell_w;
            if (px + g_cell_w > sw) break;
            Rgb fg = (cell->flags & 4) ? cell->bg : cell->fg;
            Rgb bg = (cell->flags & 4) ? cell->fg : cell->bg;

            int sel = t->sel_active && (r >= t->sel_sy && r <= t->sel_ey) &&
                      (r > t->sel_sy || c >= t->sel_sx) && (r < t->sel_ey || c <= t->sel_ex);
            if (sel) bg = th->sel_bg;

            if (bg.r != th->bg.r || bg.g != th->bg.g || bg.b != th->bg.b) {
                surf_rect(buf, sw, sh, px, py, g_cell_w, g_cell_h, bg, 255);
            }
            if (cell->ch > 32) {
                surf_draw_char(buf, sw, sh, cell->ch, px, baseline, fg, g_font_px);
                if (cell->flags & 1) surf_draw_char(buf, sw, sh, cell->ch, px + 1, baseline, fg, g_font_px);
            }
            if (cell->flags & 2) {
                surf_rect(buf, sw, sh, px, baseline + 2, g_cell_w, 1, fg, 255);
            }
        }
    }

    if (t->view_off == 0 && g_cursor_on) {
        int32_t cx = 10 + t->cur_x * g_cell_w;
        int32_t cy = 38 + t->cur_y * g_cell_h;
        surf_rect(buf, sw, sh, cx, cy, g_cell_w, g_cell_h, th->cursor, 190);
    }
}

static void send_bytes(const char* s, int len) {
    sys_out_capture(3, (void*)s, (uint64_t)len);
}

static void handle_scancode(int sc) {
    if (sc == 0x2A || sc == 0x36) { g_shift = 1; return; }
    if (sc == 0xAA || sc == 0xB6) { g_shift = 0; return; }
    if (sc == 0x1D) { g_ctrl = 1; return; }
    if (sc == 0x9D) { g_ctrl = 0; return; }
    if (sc == 0x38) { g_alt = 1; return; }
    if (sc == 0xB8) { g_alt = 0; return; }
    if (sc & 0x80) return;

    g_cursor_on = 1;
    g_blink_tick = sys_get_ticks();
    TermTab* t = &g_tabs[g_cur_tab];
    if (g_ctrl && g_shift && sc == 0x14) {
        for (int i = 0; i < TERM_MAX_TABS; i++) if (!g_tabs[i].active) { g_cur_tab = create_tab(i); break; }
        g_dirty = 1;
    } else if (g_ctrl && g_shift && sc == 0x3F) {
        g_theme_idx = (g_theme_idx + 1) % 4; g_dirty = 1;
    } else if (g_ctrl && sc == 0x0D) {
        if (g_font_px < 36) { g_font_px += 2; recalc_metrics(); g_dirty = 1; }
    } else if (g_ctrl && sc == 0x0C) {
        if (g_font_px > 10) { g_font_px -= 2; recalc_metrics(); g_dirty = 1; }
    } else if (g_ctrl && sc == 0x0B) {
        g_font_px = 16; recalc_metrics(); g_dirty = 1;
    } else if (g_shift && sc == 0x49) {
        if (t->view_off < t->scroll_top) t->view_off += 5;
        g_dirty = 1;
    } else if (g_shift && sc == 0x51) {
        t->view_off = (t->view_off > 5) ? (t->view_off - 5) : 0;
        g_dirty = 1;
    } else if (g_ctrl && g_shift && sc == 0x2F && g_clip_len > 0) {
        send_bytes(g_clipboard, g_clip_len);
    } else if (sc == 0x1C) { send_bytes("\n", 1); }
    else if (sc == 0x0E) { send_bytes("\x7f", 1); }
    else if (sc == 0x53) { send_bytes("\x1b[3~", 4); }
    else if (sc == 0x0F) { send_bytes("\t", 1); }
    else if (sc == 0x01) { send_bytes("\x1b", 1); }
    else if (sc == 0x48) { send_bytes("\x1b[A", 3); }
    else if (sc == 0x50) { send_bytes("\x1b[B", 3); }
    else if (sc == 0x4D) { send_bytes("\x1b[C", 3); }
    else if (sc == 0x4B) { send_bytes("\x1b[D", 3); }
    else if (sc == 0x47) { send_bytes("\x1b[H", 3); }
    else if (sc == 0x4F) { send_bytes("\x1b[F", 3); }
    else if (sc < 128) {
        char ch = g_shift ? k_shft[sc] : k_norm[sc];
        if (ch) {
            if (g_ctrl && ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 1);
            send_bytes(&ch, 1);
        }
    }
}

int main(int argc, char** argv) {
    if (argc >= 2) {
        int shm_id = de_atoi(argv[1]);
        if (shm_id >= 0) {
            DeWindowIpc* ipc = (DeWindowIpc*)sys_shm_map(shm_id);
            if (ipc && ipc->magic == DE_IPC_MAGIC) g_ipc = ipc;
        }
    }

    ttf_ctx_init(&g_ttf_ctx);
    int ttf_sz = fs_read("/system/font.ttf", g_ttf_buf, TTF_FILE_MAX);
    if (ttf_sz > 0 && ttf_init(&g_ttf_font, g_ttf_buf, (uint32_t)ttf_sz) == 0) {
        g_has_ttf = 1;
    }

    if (g_ipc) {
        g_surf_id = sys_shm_alloc(SURF_MAX_W * SURF_MAX_H * 4);
        if (g_surf_id >= 0) {
            g_surface = (uint32_t*)sys_shm_map(g_surf_id);
            g_ipc->surface_shm_id = g_surf_id;
        }
    } else {
        gfx_init();
    }

    create_tab(0);

    char cap_buf[4096];
    uint32_t last_key_seq = g_ipc ? g_ipc->key_seq : 0;
    uint32_t last_mouse_seq = g_ipc ? g_ipc->mouse_seq : 0;
    int32_t  last_w = 0, last_h = 0;
    PxMouse  m = {0, 0, 0};
    uint32_t prev_btn = 0;
    g_blink_tick = sys_get_ticks();

    for (;;) {
        if (g_ipc && g_ipc->close_req) break;

        uint64_t now_tk = sys_get_ticks();
        if (now_tk - g_blink_tick >= 50) {
            g_blink_tick = now_tk;
            g_cursor_on = !g_cursor_on;
            g_dirty = 1;
        }

        int got = sys_out_read(cap_buf, sizeof(cap_buf));
        if (got > 0) tab_feed(&g_tabs[g_cur_tab], (const uint8_t*)cap_buf, got);

        if (g_ipc) {
            if (g_ipc->win_w != last_w || g_ipc->win_h != last_h) {
                last_w = g_ipc->win_w; last_h = g_ipc->win_h;
                recalc_metrics(); g_dirty = 1;
            }
            if (g_ipc->key_seq != last_key_seq) {
                last_key_seq = g_ipc->key_seq;
                handle_scancode(g_ipc->key_scancode);
            }
            if (g_ipc->mouse_seq != last_mouse_seq) {
                last_mouse_seq = g_ipc->mouse_seq;
                if ((g_ipc->mouse_buttons & MOUSE_LEFT) && g_ipc->mouse_y < 32) {
                    int idx = (g_ipc->mouse_x - 10) / 138;
                    if (idx >= 0 && idx < TERM_MAX_TABS && g_tabs[idx].active) { g_cur_tab = idx; g_dirty = 1; }
                }
            }
            if (g_dirty && g_surface && g_ipc->win_w > 0 && g_ipc->win_h > 0) {
                uint32_t sw = (uint32_t)g_ipc->win_w;
                uint32_t sh = (uint32_t)g_ipc->win_h;
                if (sw > SURF_MAX_W) sw = SURF_MAX_W;
                if (sh > SURF_MAX_H) sh = SURF_MAX_H;
                render_to_surface(g_surface, (int32_t)sw, (int32_t)sh);
                g_ipc->surface_w = sw;
                g_ipc->surface_h = sh;
                g_ipc->damage_x = 0; g_ipc->damage_y = 0;
                g_ipc->damage_w = (int32_t)sw; g_ipc->damage_h = (int32_t)sh;
                g_ipc->frame_seq++;
                g_dirty = 0;
            }
        } else {
            int sc = get_scancode(0);
            if (sc > 0) handle_scancode(sc);

            get_mouse(&m);
            int ldown = (m.buttons & MOUSE_LEFT) != 0;
            int lpress = ldown && !(prev_btn & MOUSE_LEFT);
            TermTab* t = &g_tabs[g_cur_tab];
            if (lpress && m.y < 32) {
                int idx = ((int)m.x - 10) / 138;
                if (idx >= 0 && idx < TERM_MAX_TABS && g_tabs[idx].active) { g_cur_tab = idx; g_dirty = 1; }
            } else if (lpress && m.y >= 38) {
                t->sel_active = 1;
                t->sel_sx = ((int)m.x - 10) / g_cell_w; t->sel_sy = ((int)m.y - 38) / g_cell_h;
                t->sel_ex = t->sel_sx; t->sel_ey = t->sel_sy;
                g_dirty = 1;
            } else if (ldown && t->sel_active && m.y >= 38) {
                t->sel_ex = ((int)m.x - 10) / g_cell_w; t->sel_ey = ((int)m.y - 38) / g_cell_h;
                g_dirty = 1;
            }
            prev_btn = m.buttons;
            if (g_dirty) {
                render_to_surface((uint32_t*)user_fb, 1920, 1080);
                swapBuffers();
                g_dirty = 0;
            }
        }

        sys_yield();
    }
    return 0;
}
