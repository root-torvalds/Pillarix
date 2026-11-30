#pragma once
#include "de_types.h"
#include "de_theme.h"
#include "de_ipc.h"
#include "de_proto.h"

typedef enum {
    DE_CMD_RECT = 0,
    DE_CMD_ROUND_RECT,
    DE_CMD_TEXT
} DeCmdType;

typedef struct {
    DeCmdType type;
    int32_t   x, y, w, h, rad;
    DeColor   color;
    char      text[64];
} DeDrawCmd;

typedef struct DeWindow DeWindow;

typedef struct {
    bool    active;
    int32_t x, y, w, h;
    char    label[32];
    DeColor color;
    DeColor text_color;
    int32_t tag;
    void    (*on_click)(DeWindow* win, int32_t tag);
} DeButton;

struct DeWindow {
    bool     in_use;
    bool     visible;
    bool     minimized;
    bool     maximized;
    int32_t  app_id;
    uint32_t flags;

    int32_t  x, y, w, h;
    int32_t  saved_x, saved_y, saved_w, saved_h;
    char     title[64];
    DeColor  bg_color;

    /* IPC через AF_UNIX + memfd_create (в стиле Wayland) */
    int          sock_fd;
    uint32_t     client_win_id;
    int          surface_memfd;
    uint32_t     surface_w;
    uint32_t     surface_h;
    uint64_t     surface_map_len;
    bool         surface_dirty;
    int32_t      dmg_x, dmg_y, dmg_w, dmg_h;
    int32_t      last_sent_x, last_sent_y, last_sent_w, last_sent_h;

    /* Устаревший запасной вариант через SHM IPC */
    DeWindowIpc* shm_ipc;
    int          shm_id;
    int          child_tid;
    uint32_t     last_frame_seq;
    uint32_t     last_theme_req_seq;
    uint32_t     last_geom_req_seq;
    int32_t      cached_surface_shm_id;
    const uint32_t* cached_surface_ptr;

    DeDrawCmd cmds[DE_MAX_CMDS];
    uint32_t  cmd_count;

    DeButton  buttons[DE_MAX_BTNS];
    uint32_t  btn_count;

    void (*on_paint)(DeWindow* win, const DeTheme* theme);
    void (*on_direct_paint)(DeWindow* win, const DeTheme* theme, int32_t cx, int32_t cy, int32_t cw, int32_t ch);
    void (*on_close)(DeWindow* win);
};

typedef struct {
    DeWindow  pool[DE_MAX_WINDOWS];
    DeWindow* z_order[DE_MAX_WINDOWS];
    uint32_t  count;
    DeWindow* focused;

    int       listen_fd;
    int       client_fds[DE_MAX_WINDOWS];
    char      clip_text[64];

    DeWindow* drag_win;
    int32_t   drag_off_x;
    int32_t   drag_off_y;
    int32_t   resize_mode; /* 0=нет, 1=право, 2=низ, 3=право-низ, 4=лево */
    int32_t   resize_start_x;
    int32_t   resize_start_w;
    int32_t   resize_start_h;
    int32_t   resize_start_mx;
    int32_t   resize_start_my;
    int32_t   snap_side;
    int       reap_tids[DE_MAX_WINDOWS];
    int       reap_shm_ids[DE_MAX_WINDOWS];
    int       free_ipc_shm[DE_MAX_WINDOWS];
    int       free_ipc_count;
} DeWindowManager;

void de_wm_init(DeWindowManager* wm);
int de_wm_alloc_ipc_shm(DeWindowManager* wm);
DeWindow* de_wm_create_window(DeWindowManager* wm, const DeTheme* theme, const char* title,
                              int32_t x, int32_t y, int32_t w, int32_t h, int32_t app_id);
void de_wm_close_window(DeWindowManager* wm, DeWindow* win);
void de_wm_focus(DeWindowManager* wm, DeWindow* win);

void de_win_clear(DeWindow* win, DeColor bg);
void de_win_rect(DeWindow* win, int32_t x, int32_t y, int32_t w, int32_t h, DeColor c);
void de_win_round_rect(DeWindow* win, int32_t x, int32_t y, int32_t w, int32_t h, int32_t rad, DeColor c);
void de_win_text(DeWindow* win, const char* text, int32_t x, int32_t y, DeColor c);
void de_win_button(DeWindow* win, const char* label, int32_t x, int32_t y, int32_t w, int32_t h,
                   DeColor bg, DeColor fg, int32_t tag, void (*on_click)(DeWindow*, int32_t));

bool de_wm_handle_mouse(DeWindowManager* wm, const DeTheme* theme, int32_t mx, int32_t my,
                        uint32_t buttons, uint32_t prev_buttons, int32_t wheel, bool mouse_moved);
void de_wm_send_key(DeWindowManager* wm, int sc);
bool de_wm_poll_sockets(DeWindowManager* wm, const DeTheme* theme, int* out_req_theme);
bool de_wm_poll_shm(DeWindowManager* wm, const DeTheme* theme, int* out_req_theme);
bool de_wm_flush_dirty_shm(DeWindowManager* wm, const DeTheme* theme);
void de_wm_render(DeWindowManager* wm, const DeTheme* theme, int32_t mx, int32_t my);
