#pragma once
#include "de_types.h"

typedef enum {
    THEME_BREEZE = 0,
    THEME_SONOMA = 1,
    THEME_EMBER  = 2
} DeThemeId;

typedef struct {
    DeThemeId id;
    const char* name;

    DeColor wp_top;
    DeColor wp_bot;
    DeColor wp_glow1;
    DeColor wp_glow2;

    DeColor panel_bg;
    DeColor panel_border;
    DeColor dock_bg;

    DeColor win_bg;
    DeColor win_header;
    DeColor win_header_inactive;
    DeColor border_active;
    DeColor border_inactive;

    DeColor accent;
    DeColor accent_alt;
    DeColor text_primary;
    DeColor text_secondary;

    DeColor btn_close;
    DeColor btn_min;
    DeColor btn_max;

    int32_t bar_h;
    int32_t dock_h;
    int32_t win_radius;
    int32_t title_h;
} DeTheme;

static inline DeTheme de_theme_get(DeThemeId id) {
    DeTheme t;
    t.id = id;
    t.bar_h = 30;
    t.dock_h = 68;
    t.win_radius = 12;
    t.title_h = 32;

    t.btn_close = DE_RGB(255, 95, 86);
    t.btn_min   = DE_RGB(255, 189, 46);
    t.btn_max   = DE_RGB(39, 201, 63);

    t.text_primary   = DE_RGB(238, 242, 248);
    t.text_secondary = DE_RGB(152, 162, 182);

    /* Нейтральная тонкая рамка в стиле macOS без голубой окантовки */
    t.border_active   = DE_RGBA(255, 255, 255, 36);
    t.border_inactive = DE_RGBA(255, 255, 255, 16);

    if (id == THEME_SONOMA) {
        t.name = "macOS Sonoma";
        t.wp_top   = DE_RGB(16, 28, 48);
        t.wp_bot   = DE_RGB(28, 52, 78);
        t.wp_glow1 = DE_RGB(68, 160, 232);
        t.wp_glow2 = DE_RGB(92, 198, 178);
        t.panel_bg = DE_RGBA(22, 28, 40, 215);
        t.panel_border = DE_RGBA(92, 112, 142, 120);
        t.dock_bg  = DE_RGBA(26, 32, 46, 200);
        t.win_bg   = DE_RGB(30, 34, 44);
        t.win_header = DE_RGB(40, 45, 58);
        t.win_header_inactive = DE_RGB(31, 35, 45);
        t.accent     = DE_RGB(64, 148, 245);
        t.accent_alt = DE_RGB(92, 198, 178);
    } else if (id == THEME_EMBER) {
        t.name = "Red Eclipse";
        t.wp_top   = DE_RGB(22, 14, 22);
        t.wp_bot   = DE_RGB(46, 18, 32);
        t.wp_glow1 = DE_RGB(224, 72, 92);
        t.wp_glow2 = DE_RGB(238, 132, 68);
        t.panel_bg = DE_RGBA(28, 20, 26, 220);
        t.panel_border = DE_RGBA(110, 68, 82, 120);
        t.dock_bg  = DE_RGBA(32, 22, 28, 208);
        t.win_bg   = DE_RGB(29, 24, 28);
        t.win_header = DE_RGB(40, 32, 38);
        t.win_header_inactive = DE_RGB(30, 25, 29);
        t.accent     = DE_RGB(235, 92, 108);
        t.accent_alt = DE_RGB(244, 152, 82);
    } else {
        t.name = "KDE Breeze";
        t.wp_top   = DE_RGB(14, 22, 34);
        t.wp_bot   = DE_RGB(22, 42, 64);
        t.wp_glow1 = DE_RGB(42, 145, 208);
        t.wp_glow2 = DE_RGB(28, 186, 172);
        t.panel_bg = DE_RGBA(22, 27, 36, 218);
        t.panel_border = DE_RGBA(78, 96, 122, 120);
        t.dock_bg  = DE_RGBA(24, 30, 42, 205);
        t.win_bg   = DE_RGB(27, 31, 39);
        t.win_header = DE_RGB(35, 41, 52);
        t.win_header_inactive = DE_RGB(28, 32, 40);
        t.accent     = DE_RGB(61, 174, 233);
        t.accent_alt = DE_RGB(46, 204, 165);
    }
    return t;
}
