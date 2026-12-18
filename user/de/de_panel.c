#include "de_panel.h"
#include "de_gfx.h"
#define PX_USER_GFX
#include "px.h"

void de_panel_init(DePanelState* ps) {
    ps->show_apple_menu = false;
    ps->show_control_center = false;
    de_strcpy(ps->current_user, "user", sizeof(ps->current_user));
    ps->current_uid = 1000;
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

static const char* icon_for_app(int app_id) {
    if (app_id == 0) return "about";
    if (app_id == 1) return "mon";
    if (app_id == 2) return "term";
    return "default";
}

bool de_panel_handle_mouse(DePanelState* ps, const DeTheme* theme,
                           const DeShellCallbacks* cb, int32_t mx, int32_t my, bool left_pressed) {
    if (!left_pressed) return false;
    int32_t py = SCREEN_H - theme->dock_h;

    if (ps->show_control_center) {
        DeRect cc = { SCREEN_W - 284, py - 224, 272, 214 };
        if (de_pt_in_rect(mx, my, cc)) {
            if (de_pt_in_rect(mx, my, (DeRect){ cc.x + 14, cc.y + 42, 118, 40 })) {
                if (cb && cb->on_cycle_theme) cb->on_cycle_theme();
                return true;
            }
            if (de_pt_in_rect(mx, my, (DeRect){ cc.x + 140, cc.y + 42, 118, 40 })) {
                ps->show_control_center = false;
                if (cb && cb->on_open_app) cb->on_open_app(0);
                return true;
            }
            if (de_pt_in_rect(mx, my, (DeRect){ cc.x + 14, cc.y + 122, 244, 34 })) {
                ps->show_control_center = false;
                if (cb && cb->on_lock_screen) cb->on_lock_screen();
                return true;
            }
            if (de_pt_in_rect(mx, my, (DeRect){ cc.x + 14, cc.y + 166, 118, 34 })) {
                sys_reboot();
                return true;
            }
            if (de_pt_in_rect(mx, my, (DeRect){ cc.x + 140, cc.y + 166, 118, 34 })) {
                sys_shutdown();
                return true;
            }
            return true;
        }
    }

    if (my >= py && my <= SCREEN_H) {
        /* Левая кнопка Kickoff (только иконка Pillarix/Plasma, без текста) */
        if (mx >= 6 && mx <= 48) {
            ps->show_control_center = false;
            if (cb && cb->on_toggle_launcher) cb->on_toggle_launcher();
            return true;
        }
        /* Правый системный трей */
        if (mx >= SCREEN_W - 216 && mx <= SCREEN_W - 6) {
            ps->show_control_center = !ps->show_control_center;
            return true;
        }
        return false;
    }

    ps->show_control_center = false;
    return false;
}

void de_panel_render(const DePanelState* ps, const DeWindowManager* wm, const DeTheme* theme,
                     int32_t mx, int32_t my, uint64_t ticks) {
    int32_t py = SCREEN_H - theme->dock_h;

    de_gfx_fill_rect(0, py, SCREEN_W, theme->dock_h, theme->panel_bg);
    de_gfx_fill_rect(0, py, SCREEN_W, 1, theme->panel_border);

    /* Кнопка Kickoff (иконка Pillarix/Plasma) */
    bool kick_hov = (mx >= 6 && mx <= 48 && my >= py && my <= SCREEN_H);
    DeColor kick_bg = kick_hov ? DE_RGBA(61, 174, 233, 60) : DE_RGBA(255, 255, 255, 14);
    de_gfx_fill_round_rect(6, py + 4, 42, theme->dock_h - 8, 6, kick_bg);
    de_gfx_draw_icon(4, 11, py + 6, 32, theme->accent);

    de_gfx_fill_rect(54, py + 8, 1, theme->dock_h - 16, theme->panel_border);

    /* Панель задач KDE Plasma с иконками и верхним индикатором активного окна */
    int32_t tx = 62;
    for (uint32_t i = 0; i < wm->count; i++) {
        const DeWindow* w = wm->z_order[i];
        if (!w || !w->in_use) continue;
        int32_t tw = 186;
        if (tx + tw > SCREEN_W - 224) break;
        bool is_foc = (w == wm->focused && !w->minimized);
        bool hov = (mx >= tx && mx <= tx + tw && my >= py && my <= SCREEN_H);
        DeColor tbg = is_foc ? DE_RGBA(61, 174, 233, 42)
                    : hov    ? DE_RGBA(255, 255, 255, 20)
                             : DE_RGBA(255, 255, 255, 8);
        de_gfx_fill_round_rect(tx, py + 4, tw, theme->dock_h - 8, 4, tbg);
        if (is_foc) {
            de_gfx_fill_rect(tx + 2, py + 1, tw - 4, 2, theme->accent);
        }
        de_gfx_draw_icon_bin(icon_for_app(w->app_id), tx + 8, py + 10, 24, theme->accent);

        char label[20];
        int k = 0;
        while (w->title[k] && k < 17) { label[k] = w->title[k]; k++; }
        label[k] = '\0';
        de_gfx_draw_text(label, tx + 38, py + 27, is_foc ? theme->text_primary : theme->text_secondary);
        tx += tw + 6;
    }

    /* Системный трей + часы справа */
    DeColor tray_bg = ps->show_control_center ? DE_RGBA(61, 174, 233, 55) : DE_RGBA(255, 255, 255, 12);
    de_gfx_fill_round_rect(SCREEN_W - 214, py + 4, 206, theme->dock_h - 8, 5, tray_bg);
    de_gfx_draw_text(theme->name, SCREEN_W - 202, py + 27, theme->text_secondary);

    char tbuf[16];
    format_uptime(ticks, tbuf);
    de_gfx_draw_text(tbuf, SCREEN_W - 88, py + 27, theme->text_primary);

    if (ps->show_control_center) {
        DeRect cc = { SCREEN_W - 284, py - 224, 272, 214 };
        de_gfx_draw_shadow(cc.x, cc.y, cc.w, cc.h, 8, 12);
        de_gfx_fill_round_rect(cc.x, cc.y, cc.w, cc.h, 8, theme->panel_bg);
        de_gfx_stroke_round_rect(cc.x, cc.y, cc.w, cc.h, 8, theme->panel_border);

        char ubuf[48];
        de_strcpy(ubuf, "User: ", sizeof(ubuf));
        de_strcat(ubuf, ps->current_user[0] ? ps->current_user : "user", sizeof(ubuf));
        de_strcat(ubuf, ps->current_uid == 0 ? " (root)" : " (user)", sizeof(ubuf));
        de_gfx_draw_text(ubuf, cc.x + 14, cc.y + 24, theme->text_primary);

        de_gfx_fill_round_rect(cc.x + 14, cc.y + 42, 118, 40, 6, theme->accent);
        de_gfx_draw_text(theme->name, cc.x + 24, cc.y + 66, theme->text_primary);

        de_gfx_fill_round_rect(cc.x + 140, cc.y + 42, 118, 40, 6, DE_RGBA(255, 255, 255, 20));
        de_gfx_draw_text("System Info", cc.x + 154, cc.y + 66, theme->text_primary);

        PxCpuInfo cpus[8];
        int ncpu = sys_cores(cpus, 8);
        char sbuf[40];
        de_strcpy(sbuf, "CPU Cores: ", 40);
        char nbuf[8]; de_itoa(ncpu > 0 ? ncpu : 1, nbuf);
        de_strcat(sbuf, nbuf, 40);
        de_gfx_draw_text(sbuf, cc.x + 14, cc.y + 108, theme->text_secondary);

        de_gfx_fill_round_rect(cc.x + 14, cc.y + 122, 244, 34, 6, DE_RGBA(255, 255, 255, 22));
        de_gfx_draw_text("Lock / Switch User", cc.x + 62, cc.y + 144, theme->text_primary);

        de_gfx_fill_round_rect(cc.x + 14, cc.y + 166, 118, 34, 6, DE_RGB(210, 130, 42));
        de_gfx_draw_text("Reboot", cc.x + 42, cc.y + 188, theme->text_primary);
        de_gfx_fill_round_rect(cc.x + 140, cc.y + 166, 118, 34, 6, DE_RGB(205, 58, 68));
        de_gfx_draw_text("Shutdown", cc.x + 162, cc.y + 188, theme->text_primary);
    }
}
