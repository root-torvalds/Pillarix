#include "de_launcher.h"
#include "de_gfx.h"
#define PX_USER_GFX
#include "px.h"

static const char start_builtins[5][24] = {
    "Files",
    "System Monitor",
    "Terminal",
    "Desktop Settings",
    "About Pillarix OS"
};

static const char start_builtin_bins[5][16] = {
    "/de_files",
    "/de_mon",
    "/de_term",
    "/de_settings",
    "/de_about"
};

static const char start_builtin_fallback[5][16] = {
    "files",
    "mon",
    "term",
    "settings",
    "about"
};

static char start_builtin_icons[5][32];
static char disk_app_icons[12][32];
static bool builtins_icons_loaded = false;
static const int start_b_ids[5] = { 0, 1, 2, 3, 4 };

static DeRect start_get_rect(const DeTheme* theme) {
    int32_t w = 440;
    int32_t h = 340;
    int32_t x = (SCREEN_W - w) / 2 - 40;
    int32_t y = SCREEN_H - theme->dock_h - h - 20;
    return (DeRect){ x, y, w, h };
}

void de_launcher_init(DeLauncher* l) {
    l->active = false;
    l->disk_app_count = 0;
    builtins_icons_loaded = false;
}

static void scan_disk_apps(DeLauncher* l) {
    if (!builtins_icons_loaded) {
        builtins_icons_loaded = true;
        for (int i = 0; i < 5; i++) {
            if (!de_gfx_read_plx_icon(start_builtin_bins[i], start_builtin_icons[i], 32)) {
                de_strcpy(start_builtin_icons[i], start_builtin_fallback[i], 32);
            }
        }
    }

    l->disk_app_count = 0;
    PxDirEntry entries[32];
    int n = fs_list("/", entries, 32);
    for (int i = 0; i < n && l->disk_app_count < 8; i++) {
        if (entries[i].file_type == 1 && de_ends_with(entries[i].name, ".plx")) {
            int idx = l->disk_app_count++;
            de_strcpy(l->disk_apps[idx], entries[i].name, 64);

            char path[72];
            path[0] = '/'; path[1] = '\0';
            de_strcat(path, entries[i].name, 72);
            if (!de_gfx_read_plx_icon(path, disk_app_icons[idx], 32)) {
                de_strcpy(disk_app_icons[idx], "default", 32);
            }
        }
    }
}

void de_launcher_toggle(DeLauncher* l) {
    l->active = !l->active;
    if (l->active) {
        scan_disk_apps(l);
    }
}

void de_launcher_handle_key(DeLauncher* l, char ch) {
    if (!l->active) return;
    if (ch == 27) {
        l->active = false;
    }
}

bool de_launcher_handle_mouse(DeLauncher* l, const DeShellCallbacks* cb,
                              int32_t mx, int32_t my, bool left_pressed) {
    if (!l->active || !left_pressed) return false;

    DeTheme dummy = de_theme_get(THEME_BREEZE);
    DeRect box = start_get_rect(&dummy);
    if (!de_pt_in_rect(mx, my, box)) {
        l->active = false;
        return false;
    }

    for (int i = 0; i < 5; i++) {
        DeRect rr = { box.x + 16, box.y + 52 + i * 40, 200, 34 };
        if (de_pt_in_rect(mx, my, rr)) {
            l->active = false;
            if (cb && cb->on_open_app) cb->on_open_app(start_b_ids[i]);
            return true;
        }
    }

    for (int i = 0; i < l->disk_app_count && i < 5; i++) {
        DeRect rr = { box.x + 230, box.y + 52 + i * 40, 194, 34 };
        if (de_pt_in_rect(mx, my, rr)) {
            char path[72];
            path[0] = '/'; path[1] = '\0';
            de_strcat(path, l->disk_apps[i], 72);
            l->active = false;
            sys_spawn(path);
            return true;
        }
    }

    if (de_pt_in_rect(mx, my, (DeRect){ box.x + 16, box.y + box.h - 48, 130, 32 })) {
        if (cb && cb->on_cycle_theme) cb->on_cycle_theme();
        return true;
    }
    if (de_pt_in_rect(mx, my, (DeRect){ box.x + 158, box.y + box.h - 48, 126, 32 })) {
        sys_reboot();
        return true;
    }
    if (de_pt_in_rect(mx, my, (DeRect){ box.x + 296, box.y + box.h - 48, 128, 32 })) {
        sys_shutdown();
        return true;
    }

    return true;
}

void de_launcher_render(const DeLauncher* l, const DeTheme* theme, int32_t mx, int32_t my) {
    if (!l->active) return;

    DeRect box = start_get_rect(theme);
    de_gfx_draw_shadow(box.x, box.y, box.w, box.h, 16, 16);
    de_gfx_fill_round_rect(box.x, box.y, box.w, box.h, 16, theme->panel_bg);
    de_gfx_stroke_round_rect(box.x, box.y, box.w, box.h, 16, theme->panel_border);

    de_gfx_draw_text("Applications", box.x + 20, box.y + 32, theme->text_primary);
    de_gfx_draw_text("Programs (.plx)", box.x + 234, box.y + 32, theme->text_secondary);
    de_gfx_fill_rect(box.x + 16, box.y + 42, box.w - 32, 1, theme->panel_border);

    for (int i = 0; i < 5; i++) {
        DeRect rr = { box.x + 16, box.y + 52 + i * 40, 200, 34 };
        bool hov = de_pt_in_rect(mx, my, rr);
        de_gfx_fill_round_rect(rr.x, rr.y, rr.w, rr.h, 8, hov ? theme->accent : DE_RGBA(255, 255, 255, 16));
        de_gfx_draw_icon_bin(start_builtin_icons[i], rr.x + 8, rr.y + 5, 24, theme->accent);
        de_gfx_draw_text(start_builtins[i], rr.x + 38, rr.y + 22, theme->text_primary);
    }

    for (int i = 0; i < l->disk_app_count && i < 5; i++) {
        DeRect rr = { box.x + 230, box.y + 52 + i * 40, 194, 34 };
        bool hov = de_pt_in_rect(mx, my, rr);
        de_gfx_fill_round_rect(rr.x, rr.y, rr.w, rr.h, 8, hov ? theme->accent : DE_RGBA(255, 255, 255, 14));
        de_gfx_draw_icon_bin(disk_app_icons[i], rr.x + 8, rr.y + 5, 24, theme->accent_alt);
        de_gfx_draw_text(l->disk_apps[i], rr.x + 38, rr.y + 22, theme->accent_alt);
    }

    de_gfx_fill_rect(box.x + 16, box.y + box.h - 58, box.w - 32, 1, theme->panel_border);
    de_gfx_fill_round_rect(box.x + 16, box.y + box.h - 48, 130, 32, 8, DE_RGBA(255, 255, 255, 22));
    de_gfx_draw_text("Switch Theme", box.x + 28, box.y + box.h - 27, theme->text_primary);

    de_gfx_fill_round_rect(box.x + 158, box.y + box.h - 48, 126, 32, 8, DE_RGB(210, 130, 42));
    de_gfx_draw_text("Reboot", box.x + 194, box.y + box.h - 27, theme->text_primary);

    de_gfx_fill_round_rect(box.x + 296, box.y + box.h - 48, 128, 32, 8, DE_RGB(205, 58, 68));
    de_gfx_draw_text("Shut Down", box.x + 324, box.y + box.h - 27, theme->text_primary);
}
