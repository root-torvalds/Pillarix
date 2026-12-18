#include "de_launcher.h"
#include "de_apps.h"
#include "de_gfx.h"
#define PX_USER_GFX
#include "px.h"

static const char kick_cats[3][16] = {
    "All Apps",
    "System",
    "Utilities"
};
static int g_kick_cat = 0;

static void dl_copy(char* dst, const char* src, int max) {
    int i = 0;
    if (src) {
        while (src[i] && i < max - 1) { dst[i] = src[i]; i++; }
    }
    dst[i] = '\0';
}

static bool dl_starts_with(const char* s, const char* pfx) {
    int i = 0;
    while (pfx[i]) {
        if (s[i] != pfx[i]) return false;
        i++;
    }
    return true;
}

static bool dl_ends_with(const char* s, const char* sfx) {
    int sl = de_strlen(s);
    int xl = de_strlen(sfx);
    if (sl < xl) return false;
    return de_strcmp(s + sl - xl, sfx) == 0;
}

static int dl_icon_id(const char* icon) {
    if (de_strcmp(icon, "files") == 0) return 0;
    if (de_strcmp(icon, "mon") == 0) return 1;
    if (de_strcmp(icon, "term") == 0) return 2;
    if (de_strcmp(icon, "settings") == 0) return 3;
    return 4;
}

static void add_fb_item(DeLauncher* l, const char* n, const char* c, const char* e, const char* ic, int cat, int id) {
    for (int i = 0; i < l->app_count; i++) {
        if (de_strcmp(l->apps[i].name, n) == 0) return;
    }
    if (l->app_count >= DE_MAX_DESKTOP_APPS) return;
    DeDesktopApp* a = &l->apps[l->app_count++];
    dl_copy(a->name, n, 32);
    dl_copy(a->comment, c, 48);
    dl_copy(a->exec_path, e, 96);
    dl_copy(a->icon, ic, 16);
    a->category = cat;
    a->app_id = id;
}

static void add_builtin_fallback(DeLauncher* l) {
    add_fb_item(l, "Terminal",       "Qt 6 Terminal & msh-qt", "/apps/GUI/de_term",     "term",     2,  2);
    add_fb_item(l, "File Manager",   "Browse ext4 filesystem", "/apps/GUI/de_files",    "files",    2, -1);
    add_fb_item(l, "System Monitor", "Processes, CPU & Memory","/apps/GUI/de_qt_apps",  "mon",      1,  1);
    add_fb_item(l, "System Info",    "OS Info & Plasma Theme", "/apps/GUI/de_qt_apps",  "about",    1,  0);
    add_fb_item(l, "QTest Diagnostics","Mouse, Wheel & Keys",   "/apps/GUI/qtest",       "about",    2, -1);
    add_fb_item(l, "Settings",       "Desktop & Theme",        "/apps/GUI/de_settings", "settings", 1, -1);
}

static void parse_desktop_file(DeLauncher* l, const char* path) {
    if (l->app_count >= DE_MAX_DESKTOP_APPS) return;
    char buf[512];
    int n = fs_read(path, buf, sizeof(buf) - 1);
    if (n <= 0) return;
    buf[n] = '\0';

    DeDesktopApp app;
    dl_copy(app.name, "Application", 32);
    dl_copy(app.comment, "Pillarix App", 48);
    app.exec_path[0] = '\0';
    dl_copy(app.icon, "about", 16);
    app.category = 2;
    app.app_id = -1;

    int pos = 0;
    while (pos < n) {
        char line[128];
        int li = 0;
        while (pos < n && buf[pos] != '\n' && buf[pos] != '\r' && li < 127) {
            line[li++] = buf[pos++];
        }
        line[li] = '\0';
        while (pos < n && (buf[pos] == '\n' || buf[pos] == '\r')) pos++;

        if (dl_starts_with(line, "Name=")) dl_copy(app.name, line + 5, 32);
        else if (dl_starts_with(line, "Comment=")) dl_copy(app.comment, line + 8, 48);
        else if (dl_starts_with(line, "Exec=")) dl_copy(app.exec_path, line + 5, 96);
        else if (dl_starts_with(line, "Icon=")) dl_copy(app.icon, line + 5, 16);
        else if (dl_starts_with(line, "Category=")) {
            app.category = (de_strcmp(line + 9, "System") == 0) ? 1 : 2;
        } else if (dl_starts_with(line, "AppId=")) {
            app.app_id = de_atoi(line + 6);
        }
    }
    if (app.exec_path[0] || app.app_id >= 0) {
        l->apps[l->app_count++] = app;
    }
}

static DeRect kick_get_rect(const DeTheme* theme) {
    int32_t w = 480;
    int32_t h = 420;
    int32_t x = 6;
    int32_t y = SCREEN_H - theme->dock_h - h - 6;
    if (y < 10) y = 10;
    return (DeRect){ x, y, w, h };
}

void de_launcher_init(DeLauncher* l) {
    l->active = false;
    l->app_count = 0;
    g_kick_cat = 0;

    PxDirEntry ents[16];
    int cnt = fs_list("/config/apps", ents, 16);
    for (int i = 0; i < cnt && l->app_count < DE_MAX_DESKTOP_APPS; i++) {
        if (ents[i].file_type != 2 && dl_ends_with(ents[i].name, ".desktop")) {
            char full[160] = "/config/apps/";
            int fl = de_strlen(full);
            dl_copy(full + fl, ents[i].name, (int)(sizeof(full) - fl));
            parse_desktop_file(l, full);
        }
    }
    add_builtin_fallback(l);
}

void de_launcher_toggle(DeLauncher* l) {
    l->active = !l->active;
}

void de_launcher_handle_key(DeLauncher* l, char ch) {
    if (!l->active) return;
    if (ch == 27) l->active = false;
}

bool de_launcher_handle_mouse(DeLauncher* l, const DeTheme* theme, const DeShellCallbacks* cb,
                              int32_t mx, int32_t my, bool left_pressed) {
    if (!l->active || !left_pressed) return false;
    DeRect box = kick_get_rect(theme);
    if (!de_pt_in_rect(mx, my, box)) {
        l->active = false;
        return true;
    }

    for (int c = 0; c < 3; c++) {
        DeRect cr = { box.x + 8, box.y + 58 + c * 38, 132, 34 };
        if (de_pt_in_rect(mx, my, cr)) {
            g_kick_cat = c;
            return true;
        }
    }

    int32_t rx = box.x + 150;
    int32_t rw = box.w - 160;
    int row = 0;
    for (int i = 0; i < l->app_count && row < 6; i++) {
        const DeDesktopApp* a = &l->apps[i];
        if (g_kick_cat != 0 && a->category != g_kick_cat) continue;
        DeRect rr = { rx, box.y + 58 + row * 52, rw, 46 };
        row++;
        if (de_pt_in_rect(mx, my, rr)) {
            l->active = false;
            if (a->app_id >= 0 && cb && cb->on_open_app) {
                cb->on_open_app(a->app_id);
            } else if (a->exec_path[0]) {
                de_apps_spawn(a->exec_path, 0);
            }
            return true;
        }
    }

    if (de_pt_in_rect(mx, my, (DeRect){ box.x + 150, box.y + box.h - 44, 148, 32 })) {
        sys_reboot();
        return true;
    }
    if (de_pt_in_rect(mx, my, (DeRect){ box.x + 310, box.y + box.h - 44, 154, 32 })) {
        sys_shutdown();
        return true;
    }
    return true;
}

void de_launcher_render(const DeLauncher* l, const DeTheme* theme, int32_t mx, int32_t my) {
    if (!l->active) return;
    DeRect box = kick_get_rect(theme);

    de_gfx_draw_shadow(box.x, box.y, box.w, box.h, 8, 14);
    de_gfx_fill_round_rect(box.x, box.y, box.w, box.h, 8, theme->panel_bg);
    de_gfx_stroke_round_rect(box.x, box.y, box.w, box.h, 8, theme->border_active);

    de_gfx_draw_icon(4, box.x + 14, box.y + 10, 28, theme->accent);
    de_gfx_draw_text("Pillarix Plasma", box.x + 50, box.y + 29, theme->text_primary);
    de_gfx_draw_text(".desktop Menu", box.x + box.w - 118, box.y + 29, theme->text_secondary);
    de_gfx_fill_rect(box.x + 1, box.y + 46, box.w - 2, 1, theme->panel_border);
    de_gfx_fill_rect(box.x + 144, box.y + 47, 1, box.h - 48, theme->panel_border);

    for (int c = 0; c < 3; c++) {
        DeRect cr = { box.x + 8, box.y + 58 + c * 38, 130, 34 };
        bool active = (c == g_kick_cat);
        bool hov = de_pt_in_rect(mx, my, cr);
        DeColor cbg = active ? DE_RGBA(61, 174, 233, 55)
                    : hov    ? DE_RGBA(255, 255, 255, 16)
                             : DE_RGBA(0, 0, 0, 0);
        if (cbg.a > 0) de_gfx_fill_round_rect(cr.x, cr.y, cr.w, cr.h, 5, cbg);
        if (active) de_gfx_fill_rect(cr.x, cr.y + 6, 3, cr.h - 12, theme->accent);
        de_gfx_draw_text(kick_cats[c], cr.x + 14, cr.y + 22,
                         active ? theme->text_primary : theme->text_secondary);
    }

    int32_t rx = box.x + 150;
    int32_t rw = box.w - 160;
    int row = 0;
    for (int i = 0; i < l->app_count && row < 6; i++) {
        const DeDesktopApp* a = &l->apps[i];
        if (g_kick_cat != 0 && a->category != g_kick_cat) continue;
        DeRect rr = { rx, box.y + 58 + row * 52, rw, 46 };
        row++;
        bool hov = de_pt_in_rect(mx, my, rr);
        if (hov) {
            de_gfx_fill_round_rect(rr.x, rr.y, rr.w, rr.h, 6, DE_RGBA(61, 174, 233, 45));
            de_gfx_stroke_round_rect(rr.x, rr.y, rr.w, rr.h, 6, theme->accent);
        }
        de_gfx_draw_icon(dl_icon_id(a->icon), rr.x + 10, rr.y + 9, 28, theme->accent);
        de_gfx_draw_text(a->name, rr.x + 48, rr.y + 21, theme->text_primary);
        de_gfx_draw_text(a->comment, rr.x + 48, rr.y + 39, theme->text_secondary);
    }

    de_gfx_fill_round_rect(box.x + 150, box.y + box.h - 44, 148, 32, 5, DE_RGBA(210, 130, 42, 220));
    de_gfx_draw_text("Reboot", box.x + 196, box.y + box.h - 22, DE_RGB(255, 255, 255));
    de_gfx_fill_round_rect(box.x + 310, box.y + box.h - 44, 154, 32, 5, DE_RGBA(218, 68, 83, 220));
    de_gfx_draw_text("Shutdown", box.x + 350, box.y + box.h - 22, DE_RGB(255, 255, 255));
}
