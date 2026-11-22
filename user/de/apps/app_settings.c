#include "app_gfx.h"

PX_ICON("settings");

static void render(DeWindowIpc* ipc) {
    int32_t w = ipc->win_w;
    int32_t h = ipc->win_h;
    uint32_t accent = ipc->accent_rgb ? ipc->accent_rgb : app_rgb(61, 174, 233);
    uint32_t tid = ipc->theme_id;

    app_begin(ipc);
    app_fill_rect(ipc, 0, 0, w, h, app_rgb(27, 31, 39));
    app_draw_text(ipc, "Appearance & Theme (KDE + macOS)", 22, 30, 238, 242, 248);

    app_fill_rect(ipc, 22, 52, 136, 38, tid == 0 ? accent : app_rgb(45, 52, 66));
    app_draw_text(ipc, "KDE Breeze", 40, 76, 255, 255, 255);

    app_fill_rect(ipc, 170, 52, 144, 38, tid == 1 ? accent : app_rgb(45, 52, 66));
    app_draw_text(ipc, "macOS Sonoma", 184, 76, 255, 255, 255);

    app_fill_rect(ipc, 326, 52, 136, 38, tid == 2 ? accent : app_rgb(45, 52, 66));
    app_draw_text(ipc, "Red Eclipse", 344, 76, 255, 255, 255);
    app_commit(ipc);
}

int main(int argc, char** argv) {
    if (argc < 2) return 1;
    int shm_id = de_atoi(argv[1]);
    DeWindowIpc* ipc = (DeWindowIpc*)sys_shm_map(shm_id);
    if (!ipc || ipc->magic != DE_IPC_MAGIC) return 1;

    app_font_init();
    uint32_t last_mseq = ipc->mouse_seq;
    uint32_t last_tid = ipc->theme_id;
    render(ipc);

    while (!ipc->close_req) {
        bool dirty = false;
        if (ipc->theme_id != last_tid) { last_tid = ipc->theme_id; dirty = true; }
        if (ipc->mouse_seq != last_mseq) {
            last_mseq = ipc->mouse_seq;
            int32_t mx = ipc->mouse_x, my = ipc->mouse_y;
            if (my >= 52 && my <= 90) {
                if (mx >= 22 && mx <= 158) { ipc->req_theme_id = 0; ipc->theme_req_seq++; }
                else if (mx >= 170 && mx <= 314) { ipc->req_theme_id = 1; ipc->theme_req_seq++; }
                else if (mx >= 326 && mx <= 462) { ipc->req_theme_id = 2; ipc->theme_req_seq++; }
            }
            dirty = true;
        }
        if (dirty) render(ipc);
        sys_yield();
    }
    return 0;
}
