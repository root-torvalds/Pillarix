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

static DeTheme        g_theme;
static DeWindowManager g_wm;
static DePanelState   g_panel;
static DeLauncher     g_launcher;
static bool           g_gaps_enabled = true;
static bool           g_dirty = true;

static void cb_open_app(int app_id) {
    de_apps_open(&g_wm, &g_theme, app_id);
    g_dirty = true;
}

static void cb_toggle_launcher(void) {
    de_launcher_toggle(&g_launcher);
    g_dirty = true;
}

static void cb_set_theme(DeThemeId id) {
    bool keep_gaps = g_gaps_enabled;
    g_theme = de_theme_get(id);
    if (!keep_gaps) { g_theme.gap_in = 0; g_theme.gap_out = 0; }
    de_gfx_build_wallpaper(&g_theme);
    de_wm_retile(&g_wm, &g_theme);
    g_dirty = true;
}

static void cb_cycle_theme(void) {
    DeThemeId next = (DeThemeId)(((int)g_theme.id + 1) % 3);
    cb_set_theme(next);
}

static void cb_toggle_gaps(void) {
    g_gaps_enabled = !g_gaps_enabled;
    if (g_gaps_enabled) {
        g_theme.gap_in = 10;
        g_theme.gap_out = 12;
    } else {
        g_theme.gap_in = 0;
        g_theme.gap_out = 0;
    }
    de_wm_retile(&g_wm, &g_theme);
    g_dirty = true;
}

static void cb_toggle_layout(void) {
    de_wm_toggle_layout(&g_wm, &g_theme);
    g_dirty = true;
}

int main(int argc, char** argv) {
    (void)argc; (void)argv;

    g_theme = de_theme_get(THEME_AURORA);
    de_gfx_init(&g_theme);
    de_wm_init(&g_wm);
    de_panel_init(&g_panel);
    de_launcher_init(&g_launcher);

    DeAppContext app_ctx = { cb_set_theme, cb_toggle_gaps, cb_toggle_layout };
    de_apps_init(&app_ctx);

    DeShellCallbacks shell_cb = { cb_open_app, cb_toggle_launcher, cb_cycle_theme, cb_toggle_gaps };

    /* Открываем стартовую композицию в стиле Hyprland: Files слева, System Monitor справа */
    de_apps_open(&g_wm, &g_theme, 0);
    de_apps_open(&g_wm, &g_theme, 1);

    PxMouse mouse = { SCREEN_W / 2, SCREEN_H / 2, 0 };
    uint32_t prev_buttons = 0;
    int32_t prev_mx = -1, prev_my = -1;
    uint64_t last_tick = sys_get_ticks();

    for (;;) {
        get_mouse(&mouse);
        int32_t mx = (int32_t)mouse.x;
        int32_t my = (int32_t)mouse.y;
        bool left_down = (mouse.buttons & MOUSE_LEFT) != 0;
        bool left_pressed = left_down && !(prev_buttons & MOUSE_LEFT);

        if (mx != prev_mx || my != prev_my || mouse.buttons != prev_buttons) {
            g_dirty = true;
        }

        if (left_pressed || (left_down && g_wm.drag_win) || (!left_down && g_wm.drag_win)) {
            if (g_launcher.active && de_launcher_handle_mouse(&g_launcher, &shell_cb, mx, my, left_pressed)) {
                g_dirty = true;
            } else if (de_panel_handle_mouse(&g_panel, &g_wm, &g_theme, &shell_cb, mx, my, left_pressed)) {
                g_dirty = true;
            } else if (de_dock_handle_mouse(&g_wm, &g_theme, &shell_cb, mx, my, left_pressed)) {
                g_dirty = true;
            } else if (de_wm_handle_mouse(&g_wm, &g_theme, mx, my, left_down, left_pressed)) {
                g_dirty = true;
            }
        }

        /* Неблокирующая проверка клавиатуры (сценарий Hyprland) */
        int sc = get_scancode(0);
        if (sc > 0) {
            g_dirty = true;
            if (g_launcher.active) {
                de_launcher_handle_key(&g_launcher, (char)sc);
            } else {
                if (sc >= '1' && sc <= '4') de_wm_switch_workspace(&g_wm, &g_theme, sc - '1');
                else if (sc == ' ') de_launcher_toggle(&g_launcher);
                else if (sc == 't' || sc == 'T') de_wm_toggle_layout(&g_wm, &g_theme);
                else if (sc == 'q' && g_wm.focused) de_wm_close_window(&g_wm, &g_theme, g_wm.focused);
            }
        }

        uint64_t now = sys_get_ticks();
        if (now - last_tick >= 100) {
            last_tick = now;
            g_dirty = true;
        }

        if (g_dirty) {
            de_gfx_draw_wallpaper();
            de_wm_render(&g_wm, &g_theme, mx, my);
            de_dock_render(&g_wm, &g_theme, mx, my);
            de_panel_render(&g_panel, &g_wm, &g_theme, mx, my, now);
            de_launcher_render(&g_launcher, &g_theme, mx, my);
            de_gfx_draw_cursor(mx, my);
            de_gfx_swap();
            g_dirty = false;
        }

        prev_buttons = mouse.buttons;
        prev_mx = mx;
        prev_my = my;
        sys_yield();
    }

    return 0;
}
