#include "de_panel.h"
#include "de_gfx.h"
#define PX_USER_GFX
#include "px.h"

void de_panel_init(DePanelState* ps) {
    ps->show_apple_menu = false;
    ps->show_control_center = false;
}

static void format_uptime(uint64_t ticks, char* out) {
    uint64_t secs = ticks / 100;
    uint64_t mins = (secs / 60) % 60;
    uint64_t hrs  = (secs / 3600) % 24;
    uint64_t s    = secs % 60;
    int p = 0;
    out[p++] = (char)('0' + (hrs / 10));
    out[p++] = (char)('0' + (hrs % 10));
    out[p++] = ':';
    out[p++] = (char)('0' + (mins / 10));
    out[p++] = (char)('0' + (mins % 10));
    out[p++] = ':';
    out[p++] = (char)('0' + (s / 10));
    out[p++] = (char)('0' + (s % 10));
    out[p] = '\0';
}

bool de_panel_handle_mouse(DePanelState* ps, const DeTheme* theme,
                           const DeShellCallbacks* cb, int32_t mx, int32_t my, bool left_pressed) {
    if (!left_pressed) return false;

    if (ps->show_control_center) {
        DeRect cc = { SCREEN_W - 290, theme->bar_h + 6, 278, 176 };
        if (de_pt_in_rect(mx, my, cc)) {
            if (de_pt_in_rect(mx, my, (DeRect){ cc.x + 14, cc.y + 42, 120, 42 })) {
                if (cb->on_cycle_theme) cb->on_cycle_theme();
                return true;
            }
            if (de_pt_in_rect(mx, my, (DeRect){ cc.x + 144, cc.y + 42, 120, 42 })) {
                ps->show_control_center = false;
                if (cb->on_open_app) cb->on_open_app(3); /* Settings */
                return true;
            }
            if (de_pt_in_rect(mx, my, (DeRect){ cc.x + 14, cc.y + 126, 120, 34 })) {
                sys_reboot();
                return true;
            }
            if (de_pt_in_rect(mx, my, (DeRect){ cc.x + 144, cc.y + 126, 120, 34 })) {
                sys_shutdown();
                return true;
            }
            return true;
        }
    }

    if (my >= 0 && my <= theme->bar_h) {
        if (mx >= SCREEN_W - 170 && mx <= SCREEN_W - 96) {
            ps->show_control_center = !ps->show_control_center;
            return true;
        }
        return true;
    }

    ps->show_control_center = false;
    return false;
}

void de_panel_render(const DePanelState* ps, const DeWindowManager* wm, const DeTheme* theme,
                     int32_t mx, int32_t my, uint64_t ticks) {
    (void)mx; (void)my;
    de_gfx_fill_rect(0, 0, SCREEN_W, theme->bar_h, theme->panel_bg);
    de_gfx_fill_rect(0, theme->bar_h - 1, SCREEN_W, 1, theme->panel_border);

    if (wm->focused && wm->focused->in_use && !wm->focused->minimized) {
        de_gfx_draw_text(wm->focused->title, 18, 20, theme->text_primary);
    } else {
        de_gfx_draw_text("Pillarix Desktop", 18, 20, theme->text_secondary);
    }

    DeColor cc_bg = ps->show_control_center ? theme->accent : DE_RGBA(255, 255, 255, 22);
    de_gfx_fill_round_rect(SCREEN_W - 170, 4, 72, 22, 6, cc_bg);
    de_gfx_draw_text("Control", SCREEN_W - 160, 20, theme->text_primary);

    char tbuf[16];
    format_uptime(ticks, tbuf);
    de_gfx_draw_text(tbuf, SCREEN_W - 84, 20, theme->text_primary);

    if (ps->show_control_center) {
        DeRect cc = { SCREEN_W - 290, theme->bar_h + 6, 278, 176 };
        de_gfx_draw_shadow(cc.x, cc.y, cc.w, cc.h, 14, 12);
        de_gfx_fill_round_rect(cc.x, cc.y, cc.w, cc.h, 14, theme->panel_bg);
        de_gfx_stroke_round_rect(cc.x, cc.y, cc.w, cc.h, 14, theme->panel_border);

        de_gfx_draw_text("Control Center", cc.x + 16, cc.y + 26, theme->text_primary);

        de_gfx_fill_round_rect(cc.x + 14, cc.y + 42, 120, 42, 10, theme->accent);
        de_gfx_draw_text(theme->name, cc.x + 24, cc.y + 68, theme->text_primary);

        de_gfx_fill_round_rect(cc.x + 144, cc.y + 42, 120, 42, 10, DE_RGBA(255, 255, 255, 24));
        de_gfx_draw_text("Settings", cc.x + 174, cc.y + 68, theme->text_primary);

        PxCpuInfo cpus[8];
        int ncpu = sys_cores(cpus, 8);
        char sbuf[40];
        de_strcpy(sbuf, "CPU Cores: ", 40);
        char nbuf[8]; de_itoa(ncpu > 0 ? ncpu : 1, nbuf);
        de_strcat(sbuf, nbuf, 40);
        de_gfx_draw_text(sbuf, cc.x + 16, cc.y + 110, theme->text_secondary);

        de_gfx_fill_round_rect(cc.x + 14, cc.y + 126, 120, 34, 8, DE_RGB(210, 130, 42));
        de_gfx_draw_text("Reboot", cc.x + 44, cc.y + 148, theme->text_primary);
        de_gfx_fill_round_rect(cc.x + 144, cc.y + 126, 120, 34, 8, DE_RGB(205, 58, 68));
        de_gfx_draw_text("Shutdown", cc.x + 166, cc.y + 148, theme->text_primary);
    }
}
