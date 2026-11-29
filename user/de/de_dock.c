#include "de_dock.h"
#include "de_gfx.h"

bool de_dock_handle_mouse(DeWindowManager* wm, const DeTheme* theme, const DeShellCallbacks* cb,
                          int32_t mx, int32_t my, bool left_pressed) {
    (void)cb;
    if (!left_pressed || !wm || !theme) return false;
    int32_t py = SCREEN_H - theme->dock_h;
    if (my < py || my > SCREEN_H) return false;

    int32_t tx = 62;
    for (uint32_t i = 0; i < wm->count; i++) {
        DeWindow* w = wm->z_order[i];
        if (!w || !w->in_use) continue;
        int32_t tw = 186;
        if (tx + tw > SCREEN_W - 224) break;
        if (mx >= tx && mx <= tx + tw) {
            if (w == wm->focused && !w->minimized) {
                w->minimized = true;
            } else {
                w->minimized = false;
                de_wm_focus(wm, w);
            }
            return true;
        }
        tx += tw + 6;
    }
    return false;
}

void de_dock_render(const DeWindowManager* wm, const DeTheme* theme, int32_t mx, int32_t my) {
    (void)wm; (void)theme; (void)mx; (void)my;
}
