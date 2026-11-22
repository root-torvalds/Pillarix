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

#define DOCK_PINNED_COUNT 5

static const int dock_app_ids[DOCK_PINNED_COUNT]  = { 5, 0, 1, 2, 3 };
static const int dock_icon_ids[DOCK_PINNED_COUNT] = { 4, 0, 1, 2, 3 };

static const char* dock_get_label(int idx) {
    if (idx == 0) return "Start";
    if (idx == 1) return "Files";
    if (idx == 2) return "Monitor";
    if (idx == 3) return "Terminal";
    return "Settings";
}

static DeRect dock_get_rect(const DeTheme* theme, int item_count) {
    int32_t icon_w = 46;
    int32_t pad = 12;
    int32_t w = item_count * (icon_w + pad) + pad;
    int32_t h = theme->dock_h;
    int32_t x = (SCREEN_W - w) / 2;
    int32_t y = SCREEN_H - h - 10;
    return (DeRect){ x, y, w, h };
}

static bool is_app_running(const DeWindowManager* wm, int app_id) {
    for (uint32_t i = 0; i < wm->count; i++) {
        if (wm->z_order[i]->in_use && wm->z_order[i]->app_id == app_id) return true;
    }
    return false;
}

bool de_dock_handle_mouse(DeWindowManager* wm, const DeTheme* theme, const DeShellCallbacks* cb,
                          int32_t mx, int32_t my, bool left_pressed) {
    if (!left_pressed) return false;
    DeRect dr = dock_get_rect(theme, DOCK_PINNED_COUNT);
    if (!de_pt_in_rect(mx, my, dr)) return false;

    int32_t slot_w = 46;
    int32_t pad = 12;
    for (int i = 0; i < DOCK_PINNED_COUNT; i++) {
        bool is_start = (dock_icon_ids[i] == 4);
        int32_t iw = is_start ? PILLARIX_ICON_W : 44;
        int32_t ih = is_start ? PILLARIX_ICON_H : 44;
        int32_t ix = dr.x + pad + i * (slot_w + pad);
        int32_t iy = dr.y + (dr.h - ih) / 2 - (is_start ? 3 : 0);
        if (de_pt_in_rect(mx, my, (DeRect){ ix, iy, iw, ih })) {
            int app_id = dock_app_ids[i];
            if (app_id == 5) {
                if (cb->on_toggle_launcher) cb->on_toggle_launcher();
                return true;
            }
            for (uint32_t wi = 0; wi < wm->count; wi++) {
                DeWindow* w = wm->z_order[wi];
                if (w->in_use && w->app_id == app_id) {
                    w->minimized = false;
                    de_wm_focus(wm, w);
                    return true;
                }
            }
            if (cb->on_open_app) cb->on_open_app(app_id);
            return true;
        }
    }
    return true;
}

void de_dock_render(const DeWindowManager* wm, const DeTheme* theme, int32_t mx, int32_t my) {
    DeRect dr = dock_get_rect(theme, DOCK_PINNED_COUNT);
    de_gfx_draw_shadow(dr.x, dr.y, dr.w, dr.h, 18, 12);
    de_gfx_fill_round_rect(dr.x, dr.y, dr.w, dr.h, 18, theme->dock_bg);
    de_gfx_stroke_round_rect(dr.x, dr.y, dr.w, dr.h, 18, theme->panel_border);

    int32_t slot_w = 46;
    int32_t pad = 12;
    for (int i = 0; i < DOCK_PINNED_COUNT; i++) {
        bool is_start = (dock_icon_ids[i] == 4);
        int32_t iw = is_start ? PILLARIX_ICON_W : 44;
        int32_t ih = is_start ? PILLARIX_ICON_H : 44;
        int32_t ix = dr.x + pad + i * (slot_w + pad);
        int32_t iy = dr.y + (dr.h - ih) / 2 - (is_start ? 3 : 0);
        bool hov = de_pt_in_rect(mx, my, (DeRect){ ix, iy, iw, ih });

        if (hov) {
            iy -= 5;
            de_gfx_fill_round_rect(ix - 10, iy - 28, iw + 20, 22, 6, theme->panel_bg);
            de_gfx_draw_text(dock_get_label(i), ix - 2, iy - 12, theme->text_primary);
        }

        de_gfx_draw_icon(dock_icon_ids[i], ix, iy, 44, theme->accent);

        if (!is_start && is_app_running(wm, dock_app_ids[i])) {
            de_gfx_fill_circle(ix + iw / 2, dr.y + dr.h - 4, 3, theme->accent);
        }
    }
}
