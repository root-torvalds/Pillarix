#pragma once
#include <stdint.h>

#define DE_IPC_MAGIC    0x50584950u /* "PXIP" */
#define DE_WM_REG_MAGIC 0x4445574Du /* "DEWM" */
#define DE_WM_REG_PATH  "/system/de_wm_shm"

#define DE_WIN_FLAG_FRAMELESS 1u

typedef struct {
    volatile uint32_t magic;
    volatile uint32_t req_seq;
    volatile uint32_t ack_seq;
    volatile int32_t  req_w;
    volatile int32_t  req_h;
    volatile int32_t  req_pid;
    volatile int32_t  resp_shm_id;
    char              req_title[64];
    volatile uint32_t req_flags;
    volatile int32_t  req_x;
    volatile int32_t  req_y;

    /* Системный буфер обмена (Clipboard) */
    volatile uint32_t clip_seq;
    volatile uint32_t clip_len;
    char              clip_text[3072];
} DeWmRegistry;
#define DE_IPC_SHM_SIZE 65536
#define DE_IPC_MAX_CMDS 512

typedef enum {
    IPC_CMD_RECT = 0,
    IPC_CMD_TEXT = 1,
    IPC_CMD_BLIT = 2
} DeIpcCmdType;

typedef struct {
    uint8_t  type;
    uint8_t  r, g, b;
    int16_t  x, y, w, h;
    char     text[64];
} DeIpcCmd;

typedef struct {
    volatile uint32_t magic;
    volatile int32_t  win_w;
    volatile int32_t  win_h;
    volatile int32_t  win_x;
    volatile int32_t  win_y;
    volatile int32_t  req_win_x;
    volatile int32_t  req_win_y;
    volatile int32_t  req_win_w;
    volatile int32_t  req_win_h;
    volatile uint32_t geom_req_seq;

    /* Ввод от композитора DE -> приложению */
    volatile int32_t  mouse_x;
    volatile int32_t  mouse_y;
    volatile uint32_t mouse_buttons;
    volatile uint32_t mouse_seq;

    volatile int32_t  key_scancode;
    volatile uint32_t key_seq;

    volatile uint32_t close_req;

    /* Текущая тема от DE -> приложению */
    volatile uint32_t theme_id;
    volatile uint32_t accent_rgb;

    /* Ответ от приложения -> композитору DE */
    volatile uint32_t frame_seq;
    volatile uint32_t req_theme_id;
    volatile uint32_t theme_req_seq;

    /* Per-Window Pixel Surface (Wayland-style SHM framebuffer) */
    volatile int32_t  surface_shm_id;
    volatile uint32_t surface_w;
    volatile uint32_t surface_h;
    volatile int32_t  damage_x;
    volatile int32_t  damage_y;
    volatile int32_t  damage_w;
    volatile int32_t  damage_h;

    volatile uint32_t ev_write_idx;
    volatile uint32_t ev_read_idx;
    struct {
        uint8_t  type;    /* 1=mouse_press, 2=mouse_release, 3=mouse_move, 4=key, 5=mouse_wheel */
        uint8_t  buttons;
        int16_t  x, y;
        int32_t  scancode;
    } ev_ring[64];

    volatile uint32_t cmd_count;
    DeIpcCmd cmds[DE_IPC_MAX_CMDS];
} DeWindowIpc;

static inline int de_atoi(const char* s) {
    int v = 0;
    if (!s) return -1;
    while (*s == ' ') s++;
    if (*s < '0' || *s > '9') return -1;
    while (*s >= '0' && *s <= '9') {
        v = v * 10 + (*s - '0');
        s++;
    }
    return v;
}
