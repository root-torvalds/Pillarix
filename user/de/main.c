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

    /* Стартуем Terminal на входе; Qt-приложения (System Monitor / Info) запускаются из меню Пуск */
    de_apps_open(&g_wm, &g_theme, 2);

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
        bool left_released = !left_down && ((prev_buttons & MOUSE_LEFT) != 0);
        bool mouse_moved = (mx != prev_mx || my != prev_my);

        if (mouse_moved || mouse.buttons != prev_buttons) {
            g_dirty = true;
        }

        if (left_pressed || left_released || (left_down && g_wm.drag_win) || (!left_down && g_wm.drag_win) || mouse_moved) {
            if (g_launcher.active && de_launcher_handle_mouse(&g_launcher, &g_theme, &shell_cb, mx, my, left_pressed)) {
                g_dirty = true;
            } else if (left_pressed && de_panel_handle_mouse(&g_panel, &g_theme, &shell_cb, mx, my, left_pressed)) {
                g_dirty = true;
            } else if (left_pressed && de_dock_handle_mouse(&g_wm, &g_theme, &shell_cb, mx, my, left_pressed)) {
                g_dirty = true;
            } else if (!g_launcher.active && de_wm_handle_mouse(&g_wm, &g_theme, mx, my, left_down, left_pressed, mouse_moved)) {
                g_dirty = true;
            }
        }

        int sc;
        while ((sc = get_scancode(0)) > 0) {
            g_dirty = true;
            if (sc == 0x38) g_alt_down = true;
            else if (sc == 0xB8) g_alt_down = false;
            else if (g_alt_down && sc == 0x3E && g_wm.focused) {
                /* Alt + F4: закрыть активное окно */
                de_wm_close_window(&g_wm, g_wm.focused);
            } else if (g_launcher.active && sc == 0x01) {
                de_launcher_handle_key(&g_launcher, 27);
            } else {
                de_wm_send_key(&g_wm, sc);
            }
        }

        /* Всегда опрашиваем реестр новых окон, zombie-процессы и запросы смены темы */
        int req_theme = -1;
        if (de_wm_poll_shm(&g_wm, &g_theme, &req_theme)) {
            if (req_theme >= 0 && req_theme <= 2) cb_set_theme((DeThemeId)req_theme);
            g_dirty = true;
        }

        if (!g_dirty && !g_launcher.active && de_wm_flush_dirty_shm(&g_wm, &g_theme)) {
            /* Частичное обновление только изменённого прямоугольника активного окна */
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
