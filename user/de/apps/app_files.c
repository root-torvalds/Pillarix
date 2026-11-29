#include "app_gfx.h"

PX_ICON("files");

static char fm_cwd[128] = "/";
static PxDirEntry fm_entries[24];
static int fm_count = 0;

static void fm_refresh(void) {
    fm_count = fs_list(fm_cwd, fm_entries, 24);
    if (fm_count < 0) fm_count = 0;
}

static void fm_cd_up(void) {
    int len = de_strlen(fm_cwd);
    if (len <= 1) {
        de_strcpy(fm_cwd, "/", 128);
        return;
    }
    if (fm_cwd[len - 1] == '/') {
        fm_cwd[len - 1] = '\0';
        len--;
    }
    int last_slash = -1;
    for (int i = len - 1; i >= 0; i--) {
        if (fm_cwd[i] == '/') {
            last_slash = i;
            break;
        }
    }
    if (last_slash <= 0) {
        de_strcpy(fm_cwd, "/", 128);
    } else {
        fm_cwd[last_slash] = '\0';
    }
}

static void render(DeWindowIpc* ipc) {
    int32_t w = ipc->win_w;
    int32_t h = ipc->win_h;
    uint32_t accent = ipc->accent_rgb ? ipc->accent_rgb : app_rgb(61, 174, 233);

    app_begin(ipc);
    app_fill_rect(ipc, 0, 0, w, h, app_rgb(27, 31, 39));
    app_fill_rect(ipc, 0, 0, 156, h, app_rgb(22, 26, 34));
    app_draw_text(ipc, "Locations", 16, 26, 152, 162, 182);

    app_fill_rect(ipc, 12, 38, 132, 30, de_strcmp(fm_cwd, "/") == 0 ? accent : app_rgb(42, 48, 60));
    app_draw_text(ipc, "/ (Root)", 22, 58, 240, 244, 250);

    app_fill_rect(ipc, 12, 74, 132, 30, de_strcmp(fm_cwd, "/system") == 0 ? accent : app_rgb(42, 48, 60));
    app_draw_text(ipc, "/system", 22, 94, 240, 244, 250);

    app_fill_rect(ipc, 12, 110, 132, 30, de_strcmp(fm_cwd, "/user") == 0 ? accent : app_rgb(42, 48, 60));
    app_draw_text(ipc, "/user", 22, 130, 240, 244, 250);

    app_fill_rect(ipc, 170, 12, w - 186, 32, app_rgb(38, 44, 56));
    app_draw_text(ipc, fm_cwd, 184, 33, 240, 244, 250);

    int shown = 0;
    for (int i = 0; i < fm_count && shown < 12; i++) {
        if (de_strcmp(fm_entries[i].name, ".") == 0) continue;
        int32_t ry = 54 + shown * 32;
        if (ry + 28 > h) break;
        bool is_d = (fm_entries[i].file_type == 2);
        app_fill_rect(ipc, 170, ry, w - 186, 28, is_d ? app_rgb(35, 58, 78) : app_rgb(38, 42, 52));
        app_draw_text(ipc, fm_entries[i].name, 182, ry + 19, 238, 242, 248);
        shown++;
    }
    app_commit(ipc);
}

int main(int argc, char** argv) {
    DeWindowIpc* ipc = app_connect_ipc(argc, argv, 580, 400, "Files");
    if (!ipc) return 1;

    app_font_init();
    fm_refresh();

    uint32_t last_mseq = ipc->mouse_seq;
    int32_t last_w = ipc->win_w, last_h = ipc->win_h;
    render(ipc);

    while (!ipc->close_req) {
        bool dirty = false;
        if (ipc->win_w != last_w || ipc->win_h != last_h) {
            last_w = ipc->win_w; last_h = ipc->win_h;
            dirty = true;
        }
        if (ipc->mouse_seq != last_mseq) {
            last_mseq = ipc->mouse_seq;
            int32_t mx = ipc->mouse_x;
            int32_t my = ipc->mouse_y;
            if (mx >= 12 && mx <= 144) {
                if (my >= 38 && my <= 68) { de_strcpy(fm_cwd, "/", 128); fm_refresh(); dirty = true; }
                else if (my >= 74 && my <= 104) { de_strcpy(fm_cwd, "/system", 128); fm_refresh(); dirty = true; }
                else if (my >= 110 && my <= 140) { de_strcpy(fm_cwd, "/user", 128); fm_refresh(); dirty = true; }
            } else if (mx >= 170 && my >= 54) {
                int row = (my - 54) / 32;
                int cur = 0;
                for (int i = 0; i < fm_count; i++) {
                    if (de_strcmp(fm_entries[i].name, ".") == 0) continue;
                    if (cur == row) {
                        char next[128]; de_strcpy(next, fm_cwd, 128);
                        if (next[de_strlen(next) - 1] != '/') de_strcat(next, "/", 128);
                        de_strcat(next, fm_entries[i].name, 128);
                        if (fm_entries[i].file_type == 2 || fs_is_dir(next) > 0) {
                            if (de_strcmp(fm_entries[i].name, "..") == 0) fm_cd_up();
                            else de_strcpy(fm_cwd, next, 128);
                            fm_refresh();
                            dirty = true;
                        } else if (de_ends_with(fm_entries[i].name, ".plx")) {
                            sys_spawn(next);
                        }
                        break;
                    }
                    cur++;
                }
            }
        }
        if (dirty) render(ipc);
        sys_yield();
    }
    return 0;
}
