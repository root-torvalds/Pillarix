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
static uint8_t app_local_font_buf[24576];

static inline void app_font_init(void) {
    if (app_font_hdr && app_font_hdr->magic == FONT_MAGIC) return;
    void* shm = sys_shm_map(0);
    AppFontHeader* hdr = (AppFontHeader*)shm;
    if (!shm || hdr->magic != FONT_MAGIC) {
        int n = fs_read("/system/font.bin", app_local_font_buf, sizeof(app_local_font_buf));
        if (n < (int)sizeof(AppFontHeader)) return;
        shm = app_local_font_buf;
        hdr = (AppFontHeader*)shm;
        if (hdr->magic != FONT_MAGIC) return;
    }
    app_font_hdr = hdr;
    app_font_metrics = (const AppGlyphMetrics*)((const uint8_t*)shm + sizeof(AppFontHeader));
}

static inline DeWindowIpc* app_connect_ipc(int argc, char** argv, int32_t req_w, int32_t req_h, const char* title) {
    if (argc >= 2) {
        int shm_id = de_atoi(argv[1]);
        if (shm_id >= 0) {
            DeWindowIpc* ipc = (DeWindowIpc*)sys_shm_map(shm_id);
            if (ipc && ipc->magic == DE_IPC_MAGIC) return ipc;
        }
    }

    DeWmRegistry* reg = 0;
    char reg_buf[16];
    int rn = fs_read(DE_WM_REG_PATH, reg_buf, sizeof(reg_buf) - 1);
    if (rn > 0) {
        reg_buf[rn] = '\0';
        int rid = de_atoi(reg_buf);
        if (rid >= 0) {
            DeWmRegistry* cand = (DeWmRegistry*)sys_shm_map(rid);
            if (cand && cand->magic == DE_WM_REG_MAGIC) reg = cand;
        }
    }
    if (!reg) {
        for (int id = 0; id < 64; id++) {
            DeWmRegistry* cand = (DeWmRegistry*)sys_shm_map(id);
            if (cand && cand->magic == DE_WM_REG_MAGIC) {
                reg = cand;
                break;
            }
        }
    }
    if (!reg) return 0;

    reg->req_w = req_w;
    reg->req_h = req_h;
    reg->req_pid = -1;
    reg->resp_shm_id = -1;
    de_strcpy(reg->req_title, title ? title : "Application", 64);
    __sync_synchronize();
    uint32_t seq = reg->req_seq + 1;
    reg->req_seq = seq;

    for (int i = 0; i < 4000; i++) {
        if (reg->ack_seq == seq) break;
        sys_yield();
    }
    if (reg->ack_seq != seq || reg->resp_shm_id < 0) return 0;

    DeWindowIpc* ipc = (DeWindowIpc*)sys_shm_map(reg->resp_shm_id);
    if (!ipc || ipc->magic != DE_IPC_MAGIC) return 0;
    return ipc;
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
