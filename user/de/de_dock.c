#include "de_dock.h"
#include "de_gfx.h"
#if __has_include("pillarix_icon.h")
#include "pillarix_icon.h"
#else
#define PILLARIX_ICON_W 46
#define PILLARIX_ICON_H 54
#define PILLARIX_ICON_CUSTOM 0
#endif
#define PX_USER_GFX
#include "px.h"

#define DOCK_MAX_ITEMS 12

typedef struct {
    char label[32];
    char exec_path[96];
    char icon_name[32];
    int  builtin_app_id; /* 0..4 для встроенных /de_*, иначе -1 */
} DeDockItem;

static DeDockItem g_dock_items[DOCK_MAX_ITEMS];
static int        g_dock_count = 0;
static bool       g_dock_inited = false;

static int resolve_builtin_id(const char* path) {
    if (de_strcmp(path, "/de_files") == 0)    return 0;
    if (de_strcmp(path, "/de_mon") == 0)      return 1;
    if (de_strcmp(path, "/de_term") == 0)     return 2;
    if (de_strcmp(path, "/de_settings") == 0) return 3;
    if (de_strcmp(path, "/de_about") == 0)    return 4;
    return -1;
}

static bool starts_with(const char* s, const char* prefix) {
    int i = 0;
    while (prefix[i]) {
        if (s[i] != prefix[i]) return false;
        i++;
    }
    return true;
}

static void make_label_from_filename(const char* fname, char* out, int max_len) {
    int start = 0;
    while (fname[start] >= '0' && fname[start] <= '9') start++;
    if (start > 0 && (fname[start] == '_' || fname[start] == '-')) start++;
    else start = 0;

    de_strcpy(out, fname + start, max_len);
    int len = de_strlen(out);
    if (de_ends_with(out, ".lnk") && len > 4) out[len - 4] = '\0';
    else if (de_ends_with(out, ".plx") && len > 4) out[len - 4] = '\0';
    else if (de_ends_with(out, ".desktop") && len > 8) out[len - 8] = '\0';

    if (out[0] >= 'a' && out[0] <= 'z') out[0] = (char)(out[0] - 32);
}

static void parse_shortcut_file(const char* full_path, const char* fname, DeDockItem* item) {
    static uint8_t buf[512];
    int n = fs_read(full_path, buf, sizeof(buf) - 1);
    item->label[0] = '\0';
    item->exec_path[0] = '\0';
    item->icon_name[0] = '\0';
    item->builtin_app_id = -1;

    if (n >= 4 && buf[0] == 'P' && buf[1] == 'L' && buf[2] == 'X' && buf[3] == '0') {
        de_strcpy(item->exec_path, full_path, sizeof(item->exec_path));
        make_label_from_filename(fname, item->label, sizeof(item->label));
        if (!de_gfx_read_plx_icon(full_path, item->icon_name, sizeof(item->icon_name))) {
            de_strcpy(item->icon_name, "default", sizeof(item->icon_name));
        }
        item->builtin_app_id = resolve_builtin_id(item->exec_path);
        return;
    }

    if (n > 0) {
        buf[n] = '\0';
        int pos = 0;
        while (pos < n) {
            while (pos < n && (buf[pos] == '\r' || buf[pos] == '\n' || buf[pos] == ' ' || buf[pos] == '\t')) pos++;
            if (pos >= n) break;

            int line_start = pos;
            while (pos < n && buf[pos] != '\r' && buf[pos] != '\n') pos++;
            int line_end = pos;
            while (line_end > line_start && (buf[line_end - 1] == ' ' || buf[line_end - 1] == '\t')) line_end--;
            buf[line_end] = '\0';

            const char* line = (const char*)&buf[line_start];
            if (line[0] == '#' || line[0] == '\0') continue;

            if (starts_with(line, "exec=")) {
                de_strcpy(item->exec_path, line + 5, sizeof(item->exec_path));
            } else if (starts_with(line, "name=")) {
                de_strcpy(item->label, line + 5, sizeof(item->label));
            } else if (starts_with(line, "icon=")) {
                de_strcpy(item->icon_name, line + 5, sizeof(item->icon_name));
            } else if (!item->exec_path[0] && line[0] == '/') {
                de_strcpy(item->exec_path, line, sizeof(item->exec_path));
            }
        }
    }

    if (!item->exec_path[0]) {
        de_strcpy(item->exec_path, full_path, sizeof(item->exec_path));
    }
    if (!item->label[0]) {
        make_label_from_filename(fname, item->label, sizeof(item->label));
    }
    if (!item->icon_name[0]) {
        if (!de_gfx_read_plx_icon(item->exec_path, item->icon_name, sizeof(item->icon_name))) {
            de_strcpy(item->icon_name, "default", sizeof(item->icon_name));
        }
    }
    item->builtin_app_id = resolve_builtin_id(item->exec_path);
}

void de_dock_reload(void) {
    g_dock_inited = true;
    g_dock_count = 0;

    static PxDirEntry entries[24];
    int n = fs_list("/config/bar", entries, 24);
    if (n > 0) {
        /* Сортируем записи по имени для стабильного порядка в доке */
        for (int i = 0; i < n - 1; i++) {
            for (int j = i + 1; j < n; j++) {
                if (de_strcmp(entries[i].name, entries[j].name) > 0) {
                    PxDirEntry tmp = entries[i];
                    entries[i] = entries[j];
                    entries[j] = tmp;
                }
            }
        }

        for (int i = 0; i < n && g_dock_count < DOCK_MAX_ITEMS; i++) {
            if (entries[i].file_type != 1) continue;
            if (de_strcmp(entries[i].name, ".") == 0 || de_strcmp(entries[i].name, "..") == 0) continue;

            char full_path[128];
            de_strcpy(full_path, "/config/bar/", sizeof(full_path));
            de_strcat(full_path, entries[i].name, sizeof(full_path));

            parse_shortcut_file(full_path, entries[i].name, &g_dock_items[g_dock_count]);
            g_dock_count++;
        }
    }

    if (g_dock_count == 0) {
        static const char def_lbls[4][16]  = { "Files", "Monitor", "Terminal", "Settings" };
        static const char def_bins[4][16]  = { "/de_files", "/de_mon", "/de_term", "/de_settings" };
        static const char def_icons[4][16] = { "files", "mon", "term", "settings" };
        for (int i = 0; i < 4; i++) {
            de_strcpy(g_dock_items[i].label, def_lbls[i], 32);
            de_strcpy(g_dock_items[i].exec_path, def_bins[i], 96);
            if (!de_gfx_read_plx_icon(def_bins[i], g_dock_items[i].icon_name, 32)) {
                de_strcpy(g_dock_items[i].icon_name, def_icons[i], 32);
            }
            g_dock_items[i].builtin_app_id = i;
        }
        g_dock_count = 4;
    }
}

void de_dock_init(void) {
    de_dock_reload();
}

static DeRect dock_get_rect(const DeTheme* theme, int total_slots) {
    int32_t icon_w = 46;
    int32_t pad = 12;
    int32_t w = total_slots * (icon_w + pad) + pad;
    int32_t h = theme->dock_h;
    int32_t x = (SCREEN_W - w) / 2;
    int32_t y = SCREEN_H - h - 10;
    return (DeRect){ x, y, w, h };
}

static bool is_app_running(const DeWindowManager* wm, int app_id) {
    if (app_id < 0) return false;
    for (uint32_t i = 0; i < wm->count; i++) {
        if (wm->z_order[i]->in_use && wm->z_order[i]->app_id == app_id) return true;
    }
    return false;
}

bool de_dock_handle_mouse(DeWindowManager* wm, const DeTheme* theme, const DeShellCallbacks* cb,
                          int32_t mx, int32_t my, bool left_pressed) {
    if (!left_pressed) return false;
    if (!g_dock_inited) de_dock_init();

    int total_slots = 1 + g_dock_count;
    DeRect dr = dock_get_rect(theme, total_slots);
    if (!de_pt_in_rect(mx, my, dr)) return false;

    int32_t slot_w = 46;
    int32_t pad = 12;
    for (int i = 0; i < total_slots; i++) {
        bool is_start = (i == 0);
        int32_t iw = is_start ? PILLARIX_ICON_W : 44;
        int32_t ih = is_start ? PILLARIX_ICON_H : 44;
        int32_t ix = dr.x + pad + i * (slot_w + pad);
        int32_t iy = dr.y + (dr.h - ih) / 2 - (is_start ? 3 : 0);

        if (de_pt_in_rect(mx, my, (DeRect){ ix, iy, iw, ih })) {
            if (is_start) {
                if (cb && cb->on_toggle_launcher) cb->on_toggle_launcher();
                return true;
            }

            const DeDockItem* item = &g_dock_items[i - 1];
            if (item->builtin_app_id >= 0) {
                for (uint32_t wi = 0; wi < wm->count; wi++) {
                    DeWindow* w = wm->z_order[wi];
                    if (w->in_use && w->app_id == item->builtin_app_id) {
                        w->minimized = false;
                        de_wm_focus(wm, w);
                        return true;
                    }
                }
                if (cb && cb->on_open_app) cb->on_open_app(item->builtin_app_id);
            } else if (item->exec_path[0]) {
                sys_spawn(item->exec_path);
            }
            return true;
        }
    }
    return true;
}

void de_dock_render(const DeWindowManager* wm, const DeTheme* theme, int32_t mx, int32_t my) {
    if (!g_dock_inited) de_dock_init();

    int total_slots = 1 + g_dock_count;
    DeRect dr = dock_get_rect(theme, total_slots);
    de_gfx_draw_shadow(dr.x, dr.y, dr.w, dr.h, 18, 12);
    de_gfx_fill_round_rect(dr.x, dr.y, dr.w, dr.h, 18, theme->dock_bg);
    de_gfx_stroke_round_rect(dr.x, dr.y, dr.w, dr.h, 18, theme->panel_border);

    int32_t slot_w = 46;
    int32_t pad = 12;
    for (int i = 0; i < total_slots; i++) {
        bool is_start = (i == 0);
        int32_t iw = is_start ? PILLARIX_ICON_W : 44;
        int32_t ih = is_start ? PILLARIX_ICON_H : 44;
        int32_t ix = dr.x + pad + i * (slot_w + pad);
        int32_t iy = dr.y + (dr.h - ih) / 2 - (is_start ? 3 : 0);
        bool hov = de_pt_in_rect(mx, my, (DeRect){ ix, iy, iw, ih });

        const char* lbl = is_start ? "Start" : g_dock_items[i - 1].label;
        if (hov) {
            iy -= 5;
            uint32_t tw = de_gfx_measure_text(lbl);
            int32_t tip_w = (int32_t)tw + 16;
            if (tip_w < iw + 16) tip_w = iw + 16;
            int32_t tip_x = ix + iw / 2 - tip_w / 2;
            de_gfx_fill_round_rect(tip_x, iy - 28, tip_w, 22, 6, theme->panel_bg);
            de_gfx_draw_text(lbl, ix + iw / 2 - (int32_t)tw / 2, iy - 12, theme->text_primary);
        }

        if (is_start) {
            de_gfx_draw_icon(4, ix, iy, 44, theme->accent);
        } else {
            const DeDockItem* item = &g_dock_items[i - 1];
            de_gfx_draw_icon_bin(item->icon_name, ix, iy, 44, theme->accent);
            if (is_app_running(wm, item->builtin_app_id)) {
                de_gfx_fill_circle(ix + iw / 2, dr.y + dr.h - 4, 3, theme->accent);
            }
        }
    }
}
