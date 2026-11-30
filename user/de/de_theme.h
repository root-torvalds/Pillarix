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
    t.bar_h = 0;      /* KDE Plasma: единая нижняя панель без верхнего бара */
    t.dock_h = 44;    /* Высота нижней панели Plasma */
    t.win_radius = 8; /* Чёткие скругления KDE Breeze */
    t.title_h = 30;

    t.btn_close = DE_RGB(218, 68, 83);
    t.btn_min   = DE_RGB(246, 116, 0);
    t.btn_max   = DE_RGB(39, 174, 96);

    t.text_primary   = DE_RGB(239, 240, 241);
    t.text_secondary = DE_RGB(161, 169, 177);

    if (id == THEME_SONOMA) {
        t.name = "Plasma Ocean";
        t.wp_top   = DE_RGB(14, 26, 44);
        t.wp_bot   = DE_RGB(24, 52, 82);
        t.wp_glow1 = DE_RGB(56, 152, 226);
        t.wp_glow2 = DE_RGB(64, 190, 176);
        t.panel_bg = DE_RGBA(24, 30, 42, 235);
        t.panel_border = DE_RGB(64, 148, 245);
        t.dock_bg  = t.panel_bg;
        t.win_bg   = DE_RGB(28, 33, 43);
        t.win_header = DE_RGB(38, 45, 58);
        t.win_header_inactive = DE_RGB(30, 35, 45);
        t.border_active   = DE_RGB(64, 148, 245);
        t.border_inactive = DE_RGB(56, 64, 80);
        t.accent     = DE_RGB(64, 148, 245);
        t.accent_alt = DE_RGB(64, 190, 176);
    } else if (id == THEME_EMBER) {
        t.name = "Red Eclipse";
        t.wp_top   = DE_RGB(22, 14, 22);
        t.wp_bot   = DE_RGB(46, 18, 32);
        t.wp_glow1 = DE_RGB(218, 68, 83);
        t.wp_glow2 = DE_RGB(238, 132, 68);
        t.panel_bg = DE_RGBA(28, 20, 26, 235);
        t.panel_border = DE_RGB(218, 68, 83);
        t.dock_bg  = t.panel_bg;
        t.win_bg   = DE_RGB(29, 24, 28);
        t.win_header = DE_RGB(42, 32, 38);
        t.win_header_inactive = DE_RGB(30, 25, 29);
        t.border_active   = DE_RGB(218, 68, 83);
        t.border_inactive = DE_RGB(68, 52, 60);
        t.accent     = DE_RGB(218, 68, 83);
        t.accent_alt = DE_RGB(244, 152, 82);
    } else {
        t.name = "KDE Breeze";
        t.wp_top   = DE_RGB(18, 24, 34);
        t.wp_bot   = DE_RGB(24, 44, 68);
        t.wp_glow1 = DE_RGB(61, 174, 233);
        t.wp_glow2 = DE_RGB(29, 153, 147);
        t.panel_bg = DE_RGBA(35, 38, 41, 240); /* #232629 фон Breeze Dark */
        t.panel_border = DE_RGB(77, 84, 93);
        t.dock_bg  = t.panel_bg;
        t.win_bg   = DE_RGB(35, 38, 41);
        t.win_header = DE_RGB(49, 54, 59);     /* #31363b заголовок Breeze */
        t.win_header_inactive = DE_RGB(39, 43, 47);
        t.border_active   = DE_RGB(61, 174, 233); /* #3daee9 акцент Breeze Cyan */
        t.border_inactive = DE_RGB(68, 74, 82);
        t.accent     = DE_RGB(61, 174, 233);
        t.accent_alt = DE_RGB(29, 153, 147);
    }
    return t;
}
