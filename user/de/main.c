#define PX_USER_GFX
#include "px.h"
#include "de_types.h"
#include "de_theme.h"
#include "de_gfx.h"
#include "de_wm.h"
#include "de_panel.h"
#include "de_dock.h"
#include "de_launcher.h"
#include "de_apps.h"

static DeTheme         g_theme;
static DeWindowManager g_wm;
static DePanelState    g_panel;
static DeLauncher      g_launcher;
static bool            g_dirty = true;
static bool            g_alt_down = false;

/* Alt+Tab switcher state */
static bool            g_alt_tab_active = false;
static int             g_alt_tab_idx = 0;

/* OSD Toast notification */
static char            g_osd_text[64] = {0};
static uint64_t        g_osd_until = 0;

/* Desktop icons */
typedef struct {
    char label[24];
    int  icon_id;
    int  app_id;
    char exec_path[48];
} DeDesktopIcon;

static const DeDesktopIcon g_desk_icons[4] = {
    { "Terminal",  2,  2, "/apps/GUI/de_term"    },
    { "Files",     0, -1, "/apps/GUI/de_files"   },
    { "Monitor",   1,  1, "/apps/GUI/de_qt_apps" },
    { "QTest",     4, -1, "/apps/GUI/qtest"      }
};
static int g_desk_sel = -1;

static void de_osd_show(const char* text) {
    if (!text) return;
    de_strcpy(g_osd_text, text, sizeof(g_osd_text));
    g_osd_until = sys_get_ticks() + 250; /* ~2.5s */
    g_dirty = true;
}

static void de_desktop_render(int32_t mx, int32_t my) {
    for (int i = 0; i < 4; i++) {
        DeRect r = { 18, 22 + i * 92, 82, 78 };
        bool hov = de_pt_in_rect(mx, my, r);
        bool sel = (g_desk_sel == i);
        if (sel || hov) {
            DeColor bg = sel ? DE_RGBA(61, 174, 233, 65) : DE_RGBA(255, 255, 255, 24);
            de_gfx_fill_round_rect(r.x, r.y, r.w, r.h, 8, bg);
            if (sel) de_gfx_stroke_round_rect(r.x, r.y, r.w, r.h, 8, g_theme.accent);
        }
        de_gfx_draw_icon(g_desk_icons[i].icon_id, r.x + 21, r.y + 8, 40, g_theme.accent);
        uint32_t tw = de_gfx_measure_text(g_desk_icons[i].label);
        int32_t tx = r.x + (r.w - (int32_t)tw) / 2;
        if (tx < r.x + 2) tx = r.x + 2;
        de_gfx_draw_text(g_desk_icons[i].label, tx, r.y + 66, DE_RGB(240, 244, 250));
    }
}

static bool de_desktop_handle_mouse(int32_t mx, int32_t my, bool left_pressed) {
    if (!left_pressed) return false;
    for (int i = 0; i < 4; i++) {
        DeRect r = { 18, 22 + i * 92, 82, 78 };
        if (de_pt_in_rect(mx, my, r)) {
            g_desk_sel = i;
            if (g_desk_icons[i].app_id >= 0) {
                de_apps_open(&g_wm, &g_theme, g_desk_icons[i].app_id);
            } else {
                sys_spawn(g_desk_icons[i].exec_path);
            }
            de_osd_show(g_desk_icons[i].label);
            return true;
        }
    }
    if (g_desk_sel >= 0) {
        g_desk_sel = -1;
        return true;
    }
    return false;
}

static void de_alttab_render(void) {
    if (!g_alt_tab_active || g_wm.count == 0) return;
    int cnt = (int)g_wm.count;
    int32_t w = 420;
    int32_t h = 56 + cnt * 36;
    int32_t x = (SCREEN_W - w) / 2;
    int32_t y = (SCREEN_H - h) / 2;
    de_gfx_draw_shadow(x, y, w, h, 10, 18);
    de_gfx_fill_round_rect(x, y, w, h, 10, g_theme.panel_bg);
    de_gfx_stroke_round_rect(x, y, w, h, 10, g_theme.accent);
    de_gfx_draw_text("Switch Window (Alt+Tab)", x + 16, y + 26, g_theme.text_secondary);

    for (int i = 0; i < cnt; i++) {
        int zi = cnt - 1 - i;
        DeWindow* win = g_wm.z_order[zi];
        DeRect rr = { x + 12, y + 40 + i * 36, w - 24, 32 };
        bool sel = (i == (g_alt_tab_idx % cnt));
        if (sel) {
            de_gfx_fill_round_rect(rr.x, rr.y, rr.w, rr.h, 6, DE_RGBA(61, 174, 233, 85));
            de_gfx_stroke_round_rect(rr.x, rr.y, rr.w, rr.h, 6, g_theme.accent);
        }
        de_gfx_draw_text(win->title[0] ? win->title : "Window", rr.x + 12, rr.y + 21,
                         sel ? DE_RGB(255, 255, 255) : g_theme.text_primary);
    }
}

static void de_osd_render(uint64_t now) {
    if (!g_osd_text[0] || now >= g_osd_until) return;
    int32_t w = 280, h = 42;
    int32_t x = SCREEN_W - w - 18;
    int32_t y = 18;
    de_gfx_draw_shadow(x, y, w, h, 8, 10);
    de_gfx_fill_round_rect(x, y, w, h, 8, g_theme.panel_bg);
    de_gfx_stroke_round_rect(x, y, w, h, 8, g_theme.accent);
    de_gfx_fill_circle(x + 20, y + 21, 5, g_theme.accent);
    de_gfx_draw_text(g_osd_text, x + 34, y + 26, g_theme.text_primary);
}

static void cb_open_app(int app_id) {
    de_apps_open(&g_wm, &g_theme, app_id);
    g_dirty = true;
}

static void cb_toggle_launcher(void) {
    de_launcher_toggle(&g_launcher);
    g_dirty = true;
}

static void cb_set_theme(DeThemeId id) {
    g_theme = de_theme_get(id);
    de_gfx_build_wallpaper(&g_theme);
    de_osd_show(g_theme.name);
    g_dirty = true;
}

static void cb_cycle_theme(void) {
    DeThemeId next = (DeThemeId)(((int)g_theme.id + 1) % 3);
    cb_set_theme(next);
}

int main(int argc, char** argv) {
    (void)argc; (void)argv;

    g_theme = de_theme_get(THEME_BREEZE);
    de_gfx_init(&g_theme);
    de_wm_init(&g_wm);
    de_panel_init(&g_panel);
    de_launcher_init(&g_launcher);

    DeAppContext app_ctx = { cb_set_theme };
    de_apps_init(&app_ctx);

    DeShellCallbacks shell_cb = { cb_open_app, cb_toggle_launcher, cb_cycle_theme };

    de_apps_open(&g_wm, &g_theme, 2);

    PxMouseEx mouse = { (uint32_t)(SCREEN_W / 2), (uint32_t)(SCREEN_H / 2), 0, 0 };
    uint32_t prev_buttons = 0;
    int32_t prev_mx = -1, prev_my = -1;
    uint64_t last_tick = sys_get_ticks();
    bool osd_was_active = false;

    for (;;) {
        get_mouse_ex(&mouse);
        int32_t mx = (int32_t)mouse.x;
        int32_t my = (int32_t)mouse.y;
        int32_t wheel = mouse.wheel;
        bool left_down = (mouse.buttons & MOUSE_LEFT) != 0;
        bool left_pressed = left_down && !(prev_buttons & MOUSE_LEFT);
        bool btn_changed = (mouse.buttons != prev_buttons);
        bool mouse_moved = (mx != prev_mx || my != prev_my);

        if (mouse_moved || btn_changed) {
            g_dirty = true;
        }

        if (btn_changed || wheel != 0 || (left_down && g_wm.drag_win) || (!left_down && g_wm.drag_win) || mouse_moved) {
            if (g_launcher.active && de_launcher_handle_mouse(&g_launcher, &g_theme, &shell_cb, mx, my, left_pressed)) {
                g_dirty = true;
            } else if (left_pressed && de_panel_handle_mouse(&g_panel, &g_theme, &shell_cb, mx, my, left_pressed)) {
                g_dirty = true;
            } else if (left_pressed && de_dock_handle_mouse(&g_wm, &g_theme, &shell_cb, mx, my, left_pressed)) {
                g_dirty = true;
            } else if (!g_launcher.active && de_wm_handle_mouse(&g_wm, &g_theme, mx, my, mouse.buttons, prev_buttons, wheel, mouse_moved)) {
                g_dirty = true;
            } else if (!g_launcher.active && left_pressed && de_desktop_handle_mouse(mx, my, left_pressed)) {
                g_dirty = true;
            }
        }

        int sc;
        while ((sc = get_scancode(0)) > 0) {
            if (sc == 0x38) {
                g_alt_down = true;
            } else if (sc == 0xB8) {
                g_alt_down = false;
                if (g_alt_tab_active && g_wm.count > 0) {
                    int cnt = (int)g_wm.count;
                    int zi = cnt - 1 - (g_alt_tab_idx % cnt);
                    DeWindow* target = g_wm.z_order[zi];
                    if (target) {
                        target->minimized = false;
                        target->visible = true;
                        de_wm_focus(&g_wm, target);
                    }
                    g_alt_tab_active = false;
                    g_dirty = true;
                }
            } else if (g_alt_down && sc == 0x0F && g_wm.count > 0) {
                if (!g_alt_tab_active) {
                    g_alt_tab_active = true;
                    g_alt_tab_idx = (g_wm.count > 1) ? 1 : 0;
                } else {
                    g_alt_tab_idx = (g_alt_tab_idx + 1) % (int)g_wm.count;
                }
                g_dirty = true;
            } else if (g_alt_down && sc == 0x3E && g_wm.focused) {
                de_wm_close_window(&g_wm, g_wm.focused);
                g_dirty = true;
            } else if (g_launcher.active) {
                if (sc == 0x01) de_launcher_handle_key(&g_launcher, 27);
                g_dirty = true;
            } else {
                de_wm_send_key(&g_wm, sc);
            }
        }

        int req_theme = -1;
        if (de_wm_poll_shm(&g_wm, &g_theme, &req_theme)) {
            if (req_theme >= 0 && req_theme <= 2) cb_set_theme((DeThemeId)req_theme);
            g_dirty = true;
        }

        bool rendered = false;
        if (!g_dirty && !g_launcher.active && !g_alt_tab_active && de_wm_flush_dirty_shm(&g_wm, &g_theme)) {
            rendered = true;
        }

        uint64_t now = sys_get_ticks();
        bool osd_now = (g_osd_text[0] && now < g_osd_until);
        if (osd_was_active && !osd_now) {
            g_osd_text[0] = '\0';
            g_dirty = true;
        }
        osd_was_active = osd_now;

        if (now - last_tick >= 100) {
            last_tick = now;
            g_dirty = true;
        }

        if (g_dirty) {
            de_gfx_draw_wallpaper();
            de_desktop_render(mx, my);
            de_wm_render(&g_wm, &g_theme, mx, my);
            de_dock_render(&g_wm, &g_theme, mx, my);
            de_panel_render(&g_panel, &g_wm, &g_theme, mx, my, now);
            de_launcher_render(&g_launcher, &g_theme, mx, my);
            de_alttab_render();
            de_osd_render(now);
            de_gfx_swap();
            g_dirty = false;
            rendered = true;
        }

        prev_buttons = mouse.buttons;
        prev_mx = mx;
        prev_my = my;
        if (!rendered && !mouse_moved && !btn_changed && wheel == 0) {
            sys_sleep_ms(10);
        } else {
            sys_yield();
        }
    }

    return 0;
}
