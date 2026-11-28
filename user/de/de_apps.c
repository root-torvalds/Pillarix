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
    if (app_id == 0) return "Files";
    if (app_id == 1) return "System Monitor";
    if (app_id == 2) return "Terminal";
    if (app_id == 3) return "Desktop Settings";
    return "Qt 6 Widgets Demo";
}

static const char* get_app_bin(int app_id) {
    if (app_id == 0) return "/de_files";
    if (app_id == 1) return "/de_mon";
    if (app_id == 2) return "/de_term";
    if (app_id == 3) return "/de_settings";
    return "/test_qt_widgets";
}

void de_apps_open(DeWindowManager* wm, const DeTheme* theme, int app_id) {
    int32_t x = 140, y = 100, w = 720, h = 460;
    if (app_id == 0)      { x = 80;  y = 80;  w = 720; h = 460; }
    else if (app_id == 1) { x = 840; y = 80;  w = 600; h = 460; }
    else if (app_id == 2) { x = 200; y = 120; w = 800; h = 490; }
    else if (app_id == 3) { x = 280; y = 200; w = 500; h = 210; }
    else if (app_id == 4) { x = 520; y = 180; w = 540; h = 360; }

    DeWindow* win = de_wm_create_window(wm, theme, get_app_title(app_id), x, y, w, h, app_id);
    if (!win) return;

    int shm_id = sys_shm_alloc(DE_IPC_SHM_SIZE);
    if (shm_id < 0) {
        de_win_text(win, "Error: sys_shm_alloc(65536) failed", 20, 40, DE_RGB(255, 90, 90));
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

    char arg_buf[16];
    de_itoa(shm_id, arg_buf);
    int tid = sys_spawn_args(get_app_bin(app_id), arg_buf);
    if (tid < 0) {
        de_win_text(win, "Error: failed to spawn process:", 20, 40, DE_RGB(255, 90, 90));
        de_win_text(win, get_app_bin(app_id), 20, 66, DE_RGB(240, 240, 245));
        return;
    }

    win->shm_ipc = ipc;
    win->shm_id = shm_id;
    win->child_tid = tid;
}
