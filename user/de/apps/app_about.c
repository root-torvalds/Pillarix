#include "app_gfx.h"

PX_ICON("about");

static void render(DeWindowIpc* ipc) {
    int32_t w = ipc->win_w;
    int32_t h = ipc->win_h;
    uint32_t accent = ipc->accent_rgb ? ipc->accent_rgb : app_rgb(61, 174, 233);

    app_begin(ipc);
    app_fill_rect(ipc, 0, 0, w, h, app_rgb(27, 31, 39));
    app_fill_rect(ipc, w / 2 - 36, 28, 72, 72, accent);
    app_draw_text(ipc, "PX", w / 2 - 12, 72, 255, 255, 255);
    app_draw_text(ipc, "Pillarix OS", w / 2 - 48, 128, 238, 242, 248);
    app_draw_text(ipc, "Pillarix Desktop  |  Isolated SHM IPC", 56, 156, 152, 162, 182);
    app_draw_text(ipc, "Scheduler: EEVDF + SMP Work Stealing", 56, 184, 152, 162, 182);
    app_commit(ipc);
}

int main(int argc, char** argv) {
    if (argc < 2) return 1;
    int shm_id = de_atoi(argv[1]);
    DeWindowIpc* ipc = (DeWindowIpc*)sys_shm_map(shm_id);
    if (!ipc || ipc->magic != DE_IPC_MAGIC) return 1;

    app_font_init();
    int32_t last_w = ipc->win_w, last_h = ipc->win_h;
    render(ipc);

    while (!ipc->close_req) {
        if (ipc->win_w != last_w || ipc->win_h != last_h) {
            last_w = ipc->win_w; last_h = ipc->win_h;
            render(ipc);
        }
        sys_yield();
    }
    return 0;
}
