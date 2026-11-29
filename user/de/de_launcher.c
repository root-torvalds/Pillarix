#include "de_launcher.h"
#include "de_gfx.h"
#define PX_USER_GFX
#include "px.h"

static const char kick_labels[3][24] = {
    "System Info",
    "System Monitor",
    "Konsole (Terminal)"
};
static const char kick_subtitles[3][32] = {
    "OS Info & Plasma Theme",
    "Processes, CPU & Memory",
    "Command Line Shell"
};
static const char kick_icons[3][16] = {
    "about",
    "mon",
    "term"
};
static const int kick_ids[3] = { 0, 1, 2 };

static const char kick_cats[3][16] = {
    "Favorites",
    "System",
    "Utilities"
};
static int g_kick_cat = 0;

static DeRect kick_get_rect(const DeTheme* theme) {
    int32_t w = 460;
    int32_t h = 340;
    int32_t x = 6;
    int32_t y = SCREEN_H - theme->dock_h - h - 6;
    return (DeRect){ x, y, w, h };
}

void de_launcher_init(DeLauncher* l) {
    l->active = false;
    l->disk_app_count = 0;
    g_kick_cat = 0;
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

    /* Категории слева */
    for (int c = 0; c < 3; c++) {
        DeRect cr = { box.x + 8, box.y + 58 + c * 38, 132, 34 };
        if (de_pt_in_rect(mx, my, cr)) {
            g_kick_cat = c;
            return true;
        }
    }

    /* Приложения справа с учётом активного фильтра категорий */
    int32_t rx = box.x + 150;
    int32_t rw = box.w - 160;
    for (int i = 0; i < 3; i++) {
        if (g_kick_cat == 1 && i == 2) continue;
        if (g_kick_cat == 2 && i != 2) continue;
        DeRect rr = { rx, box.y + 58 + i * 56, rw, 50 };
        if (de_pt_in_rect(mx, my, rr)) {
            l->active = false;
            if (cb && cb->on_open_app) cb->on_open_app(kick_ids[i]);
            return true;
        }
    }

    /* Кнопки питания внизу Kickoff */
    if (de_pt_in_rect(mx, my, (DeRect){ box.x + 150, box.y + box.h - 44, 140, 32 })) {
        sys_reboot();
        return true;
    }
    if (de_pt_in_rect(mx, my, (DeRect){ box.x + 302, box.y + box.h - 44, 146, 32 })) {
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

    /* Шапка Kickoff: иконка Pillarix + пользователь */
    de_gfx_draw_icon(4, box.x + 14, box.y + 10, 28, theme->accent);
    de_gfx_draw_text("Pillarix Plasma", box.x + 50, box.y + 29, theme->text_primary);
    de_gfx_draw_text("KDE Breeze", box.x + box.w - 102, box.y + 29, theme->text_secondary);
    de_gfx_fill_rect(box.x + 1, box.y + 46, box.w - 2, 1, theme->panel_border);

    /* Вертикальный разделитель колонок Kickoff */
    de_gfx_fill_rect(box.x + 144, box.y + 47, 1, box.h - 48, theme->panel_border);

    /* Левая колонка: категории */
    for (int c = 0; c < 3; c++) {
        DeRect cr = { box.x + 8, box.y + 58 + c * 38, 130, 34 };
        bool active = (c == g_kick_cat);
        bool hov = de_pt_in_rect(mx, my, cr);
        DeColor cbg = active ? DE_RGBA(61, 174, 233, 55)
                    : hov    ? DE_RGBA(255, 255, 255, 16)
                             : DE_RGBA(255, 255, 255, 0);
        de_gfx_fill_round_rect(cr.x, cr.y, cr.w, cr.h, 5, cbg);
        if (active) de_gfx_fill_rect(cr.x, cr.y + 4, 3, cr.h - 8, theme->accent);
        de_gfx_draw_text(kick_cats[c], cr.x + 14, cr.y + 22,
                         active ? theme->text_primary : theme->text_secondary);
    }

    /* Правая колонка: приложения с иконками и описанием */
    int32_t rx = box.x + 152;
    int32_t rw = box.w - 162;
    for (int i = 0; i < 3; i++) {
        if (g_kick_cat == 1 && i == 2) continue; /* System: Info & Monitor */
        if (g_kick_cat == 2 && i != 2) continue; /* Utilities: Konsole */
        DeRect rr = { rx, box.y + 58 + i * 56, rw, 50 };
        bool hov = de_pt_in_rect(mx, my, rr);
        de_gfx_fill_round_rect(rr.x, rr.y, rr.w, rr.h, 6,
                               hov ? DE_RGBA(61, 174, 233, 48) : DE_RGBA(255, 255, 255, 8));
        de_gfx_draw_icon_bin(kick_icons[i], rr.x + 10, rr.y + 9, 32, theme->accent);
        de_gfx_draw_text(kick_labels[i], rr.x + 52, rr.y + 22, theme->text_primary);
        de_gfx_draw_text(kick_subtitles[i], rr.x + 52, rr.y + 40, theme->text_secondary);
    }

    /* Нижняя панель питания Kickoff */
    de_gfx_fill_rect(box.x + 145, box.y + box.h - 52, box.w - 146, 1, theme->panel_border);
    de_gfx_fill_round_rect(box.x + 152, box.y + box.h - 44, 140, 32, 5, DE_RGBA(210, 130, 42, 220));
    de_gfx_draw_text("Reboot", box.x + 196, box.y + box.h - 23, theme->text_primary);
    de_gfx_fill_round_rect(box.x + 302, box.y + box.h - 44, 146, 32, 5, DE_RGBA(218, 68, 83, 220));
    de_gfx_draw_text("Shut Down", box.x + 338, box.y + box.h - 23, theme->text_primary);
}
