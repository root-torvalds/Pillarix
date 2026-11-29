#include "de_apps.h"
#include "de_ipc.h"
#define PX_USER_GFX
#include "px.h"

static DeAppContext g_app_ctx;

void de_apps_init(const DeAppContext* ctx) {
    if (ctx) g_app_ctx = *ctx;
    (void)g_app_ctx;
}

static const char* get_app_title(int app_id) {
    if (app_id == 0) return "System Info";
    if (app_id == 1) return "System Monitor";
    return "Terminal";
}

static const char* get_app_bin(int app_id) {
    if (app_id == 2) return "/apps/GUI/de_term";
    return "/apps/GUI/de_qt_apps";
}

static const char* get_app_mode_suffix(int app_id) {
    if (app_id == 0) return ":info";
    if (app_id == 1) return ":mon";
    return "";
}

void de_apps_open(DeWindowManager* wm, const DeTheme* theme, int app_id) {
    int32_t x = 140, y = 80, w = 640, h = 440;
    if (app_id == 0)      { x = 100; y = 80;  w = 560; h = 380; }
    else if (app_id == 1) { x = 900; y = 60;  w = 680; h = 460; }
    else if (app_id == 2) { x = 60;  y = 60;  w = 800; h = 500; }

    DeWindow* win = de_wm_create_window(wm, theme, get_app_title(app_id), x, y, w, h, app_id);
    if (!win) return;

    int shm_id = de_wm_alloc_ipc_shm(wm);
    if (shm_id < 0) {
        de_win_text(win, "Error: sys_shm_alloc failed", 20, 40, DE_RGB(255, 90, 90));
        return;
    }

    DeWindowIpc* ipc = (DeWindowIpc*)sys_shm_map(shm_id);
    if (!ipc) {
        de_win_text(win, "Error: sys_shm_map failed", 20, 40, DE_RGB(255, 90, 90));
        return;
    }

    ipc->magic = DE_IPC_MAGIC;
    ipc->win_w = w;
    ipc->win_h = h - theme->title_h;
    ipc->mouse_x = 0;
    ipc->mouse_y = 0;
    ipc->mouse_buttons = 0;
    ipc->mouse_seq = 0;
    ipc->key_scancode = 0;
    ipc->key_seq = 0;
    ipc->close_req = 0;
    ipc->theme_id = (uint32_t)theme->id;
    ipc->accent_rgb = ((uint32_t)theme->accent.r << 16) | ((uint32_t)theme->accent.g << 8) | theme->accent.b;
    ipc->frame_seq = 0;
    ipc->req_theme_id = 0;
    ipc->theme_req_seq = 0;
    ipc->surface_shm_id = -1;
    ipc->surface_w = 0;
    ipc->surface_h = 0;
    ipc->damage_x = 0; ipc->damage_y = 0; ipc->damage_w = 0; ipc->damage_h = 0;
    ipc->ev_write_idx = 0;
    ipc->ev_read_idx = 0;
    ipc->cmd_count = 0;

    char arg_buf[32];
    de_itoa(shm_id, arg_buf);
    const char* suf = get_app_mode_suffix(app_id);
    int len = de_strlen(arg_buf);
    for (int i = 0; suf[i] && len < 30; i++) {
        arg_buf[len++] = suf[i];
    }
    arg_buf[len] = '\0';

    int tid = sys_spawn_async(get_app_bin(app_id), arg_buf);
    if (tid < 0) {
        de_win_text(win, "Error: failed to spawn process:", 20, 40, DE_RGB(255, 90, 90));
        de_win_text(win, get_app_bin(app_id), 20, 66, DE_RGB(240, 240, 245));
        return;
    }

    win->shm_ipc = ipc;
    win->shm_id = shm_id;
    win->child_tid = -1; (void)tid;
}
