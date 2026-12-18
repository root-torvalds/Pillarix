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
#include "de_login.h"
#include "de_posix_sock.h"

#define SC_ESC          0x01
#define SC_TAB          0x0F
#define SC_LALT_MAKE    0x38
#define SC_LALT_BREAK   0xB8
#define SC_F4           0x3E

#define DESK_STRIP_X    12
#define DESK_STRIP_Y    16
#define DESK_STRIP_W    96
#define DESK_STRIP_H    380

static DeTheme         g_theme;
static DeWindowManager g_wm;
static DePanelState    g_panel;
static DeLauncher      g_launcher;
static DeLoginState    g_login;
static bool            g_first_login_done = false;
static bool            g_dirty = true;
static bool            g_alt_down = false;

static bool            g_alt_tab_active = false;
static int             g_alt_tab_idx = 0;

static char            g_osd_text[64] = {0};
static uint64_t        g_osd_until = 0;

typedef struct {
    char label[24];
    int  icon_id;
    int  app_id;
    char exec_path[48];
} DeDesktopIcon;

static const DeDesktopIcon g_desk_icons[] = {
    { "Terminal",  2,  2, "/apps/GUI/de_term"    },
    { "Files",     0, -1, "/apps/GUI/de_files"   },
    { "Monitor",   1,  1, "/apps/GUI/de_qt_apps" },
    { "QTest",     4, -1, "/apps/GUI/qtest"      }
};

#define DESK_ICON_COUNT ((int)(sizeof(g_desk_icons) / sizeof(g_desk_icons[0])))

static int      g_desk_sel = -1;
static uint32_t g_desk_click_tick = 0;
static int32_t  g_desk_click_x = 0;
static int32_t  g_desk_click_y = 0;
static int32_t  g_desk_tw[DESK_ICON_COUNT] = { 56, 36, 52, 40 };

static inline int32_t iabs32(int32_t v) {
    return v < 0 ? -v : v;
}

static void de_osd_show(const char *text) {
    if (!text) return;
    de_strcpy(g_osd_text, text, sizeof(g_osd_text));
    g_osd_until = sys_get_ticks() + 250; /* ~2.5s */
    g_dirty = true;
}

static void de_desktop_render(int32_t mx, int32_t my) {
    for (int i = 0; i < DESK_ICON_COUNT; i++) {
        DeRect r = { 18, 22 + i * 92, 82, 78 };
        bool hov = de_pt_in_rect(mx, my, r);
        bool sel = (g_desk_sel == i);
        if (sel || hov) {
            DeColor bg = sel ? DE_RGBA(61, 174, 233, 65) : DE_RGBA(255, 255, 255, 24);
            de_gfx_fill_round_rect(r.x, r.y, r.w, r.h, 8, bg);
            if (sel) {
                de_gfx_stroke_round_rect(r.x, r.y, r.w, r.h, 8, g_theme.accent);
            }
        }
        de_gfx_draw_icon(g_desk_icons[i].icon_id, r.x + 21, r.y + 8, 40, g_theme.accent);
        int32_t tx = r.x + (r.w - g_desk_tw[i]) / 2;
        if (tx < r.x + 2) tx = r.x + 2;
        de_gfx_draw_text(g_desk_icons[i].label, tx, r.y + 66, DE_RGB(240, 244, 250));
    }
}

static void de_desktop_redraw_strip(int32_t mx, int32_t my) {
    de_gfx_set_clip((DeRect){ DESK_STRIP_X, DESK_STRIP_Y, DESK_STRIP_W, DESK_STRIP_H });
    de_gfx_draw_wallpaper();
    de_desktop_render(mx, my);
    de_gfx_reset_clip();
    de_gfx_swap_rect(DESK_STRIP_X, DESK_STRIP_Y, DESK_STRIP_W, DESK_STRIP_H);
}

static bool de_desktop_handle_click(int32_t mx, int32_t my, uint32_t ev_tick) {
    for (int i = 0; i < DESK_ICON_COUNT; i++) {
        DeRect r = { 18, 22 + i * 92, 82, 78 };
        if (!de_pt_in_rect(mx, my, r)) continue;

        bool is_dbl = (g_desk_sel == i) &&
                      ((ev_tick - g_desk_click_tick) <= 60) &&
                      (iabs32(mx - g_desk_click_x) <= 16) &&
                      (iabs32(my - g_desk_click_y) <= 16);
        if (is_dbl) {
            g_desk_sel = -1;
            g_desk_click_tick = 0;
            if (g_desk_icons[i].app_id >= 0) {
                de_apps_open(&g_wm, &g_theme, g_desk_icons[i].app_id);
            } else {
                de_apps_spawn(g_desk_icons[i].exec_path, 0);
            }
            de_osd_show(g_desk_icons[i].label);
            return true;
        }

        g_desk_sel = i;
        g_desk_click_tick = ev_tick;
        g_desk_click_x = mx;
        g_desk_click_y = my;
        de_desktop_redraw_strip(mx, my);
        return false;
    }

    if (g_desk_sel >= 0) {
        g_desk_sel = -1;
        de_desktop_redraw_strip(mx, my);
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
        DeWindow *win = g_wm.z_order[zi];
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
    cb_set_theme((DeThemeId)(((int)g_theme.id + 1) % 3));
}

static void cb_lock_screen(void) {
    de_login_show(&g_login);
    g_dirty = true;
}

static bool handle_keyboard_events(void) {
    bool had_ev = false;
    int sc;

    while ((sc = get_scancode(0)) > 0) {
        had_ev = true;
        if (g_login.active) {
            de_login_handle_scancode(&g_login, sc);
            g_dirty = true;
            continue;
        }
        if (sc == SC_LALT_MAKE) {
            g_alt_down = true;
        } else if (sc == SC_LALT_BREAK) {
            g_alt_down = false;
            if (g_alt_tab_active && g_wm.count > 0) {
                int cnt = (int)g_wm.count;
                int zi = cnt - 1 - (g_alt_tab_idx % cnt);
                DeWindow *target = g_wm.z_order[zi];
                if (target) {
                    target->minimized = false;
                    target->visible = true;
                    de_wm_focus(&g_wm, target);
                }
                g_alt_tab_active = false;
                g_dirty = true;
            }
        } else if (g_alt_down && sc == SC_TAB && g_wm.count > 0) {
            if (!g_alt_tab_active) {
                g_alt_tab_active = true;
                g_alt_tab_idx = (g_wm.count > 1) ? 1 : 0;
            } else {
                g_alt_tab_idx = (g_alt_tab_idx + 1) % (int)g_wm.count;
            }
            g_dirty = true;
        } else if (g_alt_down && sc == SC_F4 && g_wm.focused) {
            de_wm_close_window(&g_wm, g_wm.focused);
            g_dirty = true;
        } else if (g_launcher.active) {
            if (sc == SC_ESC) de_launcher_handle_key(&g_launcher, 27);
            g_dirty = true;
        } else {
            de_wm_send_key(&g_wm, sc);
        }
    }
    return had_ev;
}

static void wait_for_events(void) {
    PxPollFd pfds[DE_MAX_WINDOWS + 1];
    uint64_t nfds = 0;

    if (g_wm.listen_fd >= 0) {
        pfds[nfds++] = (PxPollFd){ .fd = g_wm.listen_fd, .events = PX_POLLIN, .revents = 0 };
    }
    for (int k = 0; k < DE_MAX_WINDOWS; k++) {
        if (g_wm.client_fds[k] >= 0) {
            pfds[nfds++] = (PxPollFd){ .fd = g_wm.client_fds[k], .events = PX_POLLIN, .revents = 0 };
        }
    }

    if (nfds > 0) {
        px_poll(pfds, nfds, 10);
    } else {
        sys_sleep_ms(10);
    }
}

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;

    g_theme = de_theme_get(THEME_BREEZE);
    de_gfx_init(&g_theme);
    de_wm_init(&g_wm);
    if (g_wm.listen_fd < 0) de_osd_show("AF_UNIX ERR");
    de_panel_init(&g_panel);
    de_launcher_init(&g_launcher);
    de_login_init(&g_login);

    DeAppContext app_ctx = { cb_set_theme };
    de_apps_init(&app_ctx);

    DeShellCallbacks shell_cb = { cb_open_app, cb_toggle_launcher, cb_cycle_theme, cb_lock_screen };

    for (int i = 0; i < DESK_ICON_COUNT; i++) {
        uint32_t w = de_gfx_measure_text(g_desk_icons[i].label);
        if (w > 0) g_desk_tw[i] = (int32_t)w;
    }

    int32_t cur_mx = SCREEN_W / 2;
    int32_t cur_my = SCREEN_H / 2;
    uint32_t prev_buttons = 0;
    uint64_t last_tick = sys_get_ticks();
    bool osd_was_active = false;

    for (;;) {
        bool had_ev = false;
        PxMouseEv mev;

        while (poll_mouse_event(&mev) > 0) {
            had_ev = true;
            cur_mx = mev.x;
            cur_my = mev.y;
            bool left_pressed = (mev.type == 1 && (mev.wheel & MOUSE_LEFT) != 0);
            bool btn_changed = (mev.type == 1 || mev.type == 2);
            bool mouse_moved = (mev.type == 3);
            int32_t wheel = (mev.type == 5) ? mev.wheel : 0;
            uint32_t ev_btns = mev.buttons;
            uint32_t ev_prev = prev_buttons;

            if (mev.type == 1) ev_prev = ev_btns & ~(uint32_t)mev.wheel;
            else if (mev.type == 2) ev_prev = ev_btns | (uint32_t)mev.wheel;

            if (btn_changed || (mouse_moved && (g_login.active || g_launcher.active || g_wm.drag_win || g_alt_tab_active))) {
                g_dirty = true;
            }

            if (g_login.active) {
                if (de_login_handle_mouse(&g_login, &g_theme, cur_mx, cur_my, left_pressed, cb_cycle_theme)) {
                    g_dirty = true;
                }
            } else if (g_launcher.active && de_launcher_handle_mouse(&g_launcher, &g_theme, &shell_cb, cur_mx, cur_my, left_pressed)) {
                g_dirty = true;
            } else if (left_pressed && de_panel_handle_mouse(&g_panel, &g_theme, &shell_cb, cur_mx, cur_my, left_pressed)) {
                g_dirty = true;
            } else if (left_pressed && de_dock_handle_mouse(&g_wm, &g_theme, &shell_cb, cur_mx, cur_my, left_pressed)) {
                g_dirty = true;
            } else if (!g_launcher.active && de_wm_handle_mouse(&g_wm, &g_theme, cur_mx, cur_my, ev_btns, ev_prev, wheel, mouse_moved)) {
                if (btn_changed || wheel != 0 || g_wm.drag_win) g_dirty = true;
            } else if (!g_launcher.active && left_pressed && de_desktop_handle_click(cur_mx, cur_my, mev.tick)) {
                g_dirty = true;
            }

            prev_buttons = ev_btns;
        }

        if (handle_keyboard_events()) {
            had_ev = true;
        }

        if (!g_login.active) {
            int req_theme = -1;
            if (de_wm_poll_sockets(&g_wm, &g_theme, &req_theme)) {
                if (req_theme >= 0 && req_theme <= 2) cb_set_theme((DeThemeId)req_theme);
                g_dirty = true;
            }
            if (de_wm_poll_shm(&g_wm, &g_theme, &req_theme)) {
                if (req_theme >= 0 && req_theme <= 2) cb_set_theme((DeThemeId)req_theme);
                g_dirty = true;
            }
        }

        if (g_login.authenticated) {
            g_login.authenticated = false;
            g_login.active = false;
            de_apps_set_session(g_login.logged_uid, g_login.logged_gid);
            de_strcpy(g_panel.current_user, g_login.logged_user, sizeof(g_panel.current_user));
            g_panel.current_uid = g_login.logged_uid;
            if (!g_first_login_done) {
                de_apps_open(&g_wm, &g_theme, 2);
                g_first_login_done = true;
            }
            char welcome[64];
            de_strcpy(welcome, "Welcome, ", sizeof(welcome));
            de_strcat(welcome, g_login.logged_user, sizeof(welcome));
            de_osd_show(welcome);
            g_dirty = true;
        }

        bool rendered = false;
        if (!g_login.active && !g_dirty && !g_launcher.active && !g_alt_tab_active && de_wm_flush_dirty_shm(&g_wm, &g_theme)) {
            rendered = true;
        }

        uint64_t now = sys_get_ticks();
        bool osd_now = (g_osd_text[0] && now < g_osd_until);
        if (!g_login.active && osd_was_active && !osd_now) {
            g_osd_text[0] = '\0';
            if (!g_dirty) {
                int32_t ox = SCREEN_W - 306, oy = 10, ow = 296, oh = 58;
                de_gfx_set_clip((DeRect){ ox, oy, ow, oh });
                de_gfx_draw_wallpaper();
                de_wm_render(&g_wm, &g_theme, cur_mx, cur_my);
                de_gfx_reset_clip();
                de_gfx_swap_rect(ox, oy, ow, oh);
                rendered = true;
            }
        }
        osd_was_active = osd_now;

        if (!g_login.active && !g_dirty && now - last_tick >= 100) {
            last_tick = now;
            int32_t py = SCREEN_H - g_theme.dock_h;
            de_gfx_set_clip((DeRect){ SCREEN_W - 220, py, 220, g_theme.dock_h });
            de_panel_render(&g_panel, &g_wm, &g_theme, cur_mx, cur_my, now);
            de_gfx_reset_clip();
            de_gfx_swap_rect(SCREEN_W - 220, py, 220, g_theme.dock_h);
            rendered = true;
        }

        if (g_dirty) {
            if (g_login.active) {
                de_login_render(&g_login, &g_theme, cur_mx, cur_my, now);
            } else {
                de_gfx_draw_wallpaper();
                de_desktop_render(cur_mx, cur_my);
                de_wm_render(&g_wm, &g_theme, cur_mx, cur_my);
                de_dock_render(&g_wm, &g_theme, cur_mx, cur_my);
                de_panel_render(&g_panel, &g_wm, &g_theme, cur_mx, cur_my, now);
                de_launcher_render(&g_launcher, &g_theme, cur_mx, cur_my);
                de_alttab_render();
                de_osd_render(now);
            }
            de_gfx_swap();
            g_dirty = false;
            rendered = true;
        }

        if (!rendered && !had_ev && !g_wm.drag_win) {
            wait_for_events();
        } else {
            sys_yield();
        }
    }
}
