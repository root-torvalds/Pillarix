#pragma once
#define PX_USER_GFX
#include "px.h"
#include "de_types.h"
#include "de_ipc.h"

#define FONT_MAGIC 0x544E4F46u

typedef struct __attribute__((packed)) {
    int width;
    int rows;
    int bitmap_left;
    int bitmap_top;
    int advance_x;
    uint32_t pixel_offset;
} AppGlyphMetrics;

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint32_t glyph_count;
    uint32_t bitmap_size;
    uint32_t reserved;
} AppFontHeader;

static const AppFontHeader* app_font_hdr = 0;
static const AppGlyphMetrics* app_font_metrics = 0;
static uint32_t app_pending_cnt = 0;

static inline void app_font_init(void) {
    if (app_font_hdr && app_font_hdr->magic == FONT_MAGIC) return;
    void* shm = sys_shm_map(0);
    if (!shm) return;
    AppFontHeader* hdr = (AppFontHeader*)shm;
    if (hdr->magic != FONT_MAGIC) return;
    app_font_hdr = hdr;
    app_font_metrics = (const AppGlyphMetrics*)((const uint8_t*)shm + sizeof(AppFontHeader));
}

static inline uint32_t app_rgb(uint8_t r, uint8_t g, uint8_t b) {
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static inline void app_begin(DeWindowIpc* ipc) {
    (void)ipc;
    app_pending_cnt = 0;
}

static inline void app_commit(DeWindowIpc* ipc) {
    ipc->cmd_count = app_pending_cnt;
    ipc->frame_seq++;
}

static inline void app_fill_rect(DeWindowIpc* ipc, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t col) {
    if (app_pending_cnt >= DE_IPC_MAX_CMDS) return;
    DeIpcCmd* c = &ipc->cmds[app_pending_cnt++];
    c->type = IPC_CMD_RECT;
    c->r = (uint8_t)((col >> 16) & 0xFF);
    c->g = (uint8_t)((col >> 8) & 0xFF);
    c->b = (uint8_t)(col & 0xFF);
    c->x = (int16_t)x; c->y = (int16_t)y;
    c->w = (int16_t)w; c->h = (int16_t)h;
    c->text[0] = '\0';
}

static inline int32_t app_char_adv(char ch) {
    uint8_t uc = (uint8_t)ch;
    if (!app_font_hdr || !app_font_metrics || uc >= app_font_hdr->glyph_count) return 8;
    return app_font_metrics[uc].advance_x;
}

static inline int32_t app_measure_text(const char* s) {
    int32_t w = 0;
    if (!s) return 0;
    for (int i = 0; s[i]; i++) w += app_char_adv(s[i]);
    return w;
}

static inline void app_draw_text(DeWindowIpc* ipc, const char* s, int32_t x, int32_t y, uint8_t r, uint8_t g, uint8_t b) {
    if (!s || !s[0] || app_pending_cnt >= DE_IPC_MAX_CMDS) return;
    DeIpcCmd* c = &ipc->cmds[app_pending_cnt++];
    c->type = IPC_CMD_TEXT;
    c->r = r; c->g = g; c->b = b;
    c->x = (int16_t)x; c->y = (int16_t)y;
    c->w = 0; c->h = 0;
    de_strcpy(c->text, s, 64);
}

static inline int32_t app_draw_char(DeWindowIpc* ipc, char ch, int32_t x, int32_t y, uint8_t r, uint8_t g, uint8_t b) {
    char buf[2]; buf[0] = ch; buf[1] = '\0';
    app_draw_text(ipc, buf, x, y, r, g, b);
    return app_char_adv(ch);
}
