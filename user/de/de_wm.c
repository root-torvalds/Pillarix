#define PX_USER_GFX
#include "px.h"
#include "de_wm.h"
#include "de_gfx.h"

static DeRect get_work_area(const DeTheme* theme) {
    DeRect r;
    r.x = 12;
    r.y = theme->bar_h + 10;
    r.w = SCREEN_W - 24;
    r.h = SCREEN_H - theme->bar_h - theme->dock_h - 30;
    return r;
}

static void sync_ipc_dims(DeWindow* w, const DeTheme* theme) {
    if (!w || !w->shm_ipc) return;
    int32_t cw = w->w;
    int32_t ch = w->h - theme->title_h;
    if (cw < 100) cw = 100;
    if (ch < 80) ch = 80;
    w->shm_ipc->win_w = cw;
    w->shm_ipc->win_h = ch;
    w->shm_ipc->theme_id = (uint32_t)theme->id;
    w->shm_ipc->accent_rgb = ((uint32_t)theme->accent.r << 16) | ((uint32_t)theme->accent.g << 8) | theme->accent.b;
}

void de_wm_init(DeWindowManager* wm) {
    wm->count = 0;
    wm->focused = 0;
    wm->drag_win = 0;
    wm->resize_mode = 0;
    wm->snap_side = 0;
    for (int i = 0; i < DE_MAX_WINDOWS; i++) {
        wm->pool[i].in_use = false;
        wm->pool[i].shm_ipc = 0;
        wm->z_order[i] = 0;
    }
}

void de_win_clear(DeWindow* win, DeColor bg) {
    if (!win) return;
    win->bg_color = bg;
    win->cmd_count = 0;
    win->btn_count = 0;
}

void de_win_rect(DeWindow* win, int32_t x, int32_t y, int32_t w, int32_t h, DeColor c) {
    if (!win || win->cmd_count >= DE_MAX_CMDS) return;
    DeDrawCmd* cmd = &win->cmds[win->cmd_count++];
    cmd->type = DE_CMD_RECT;
    cmd->x = x; cmd->y = y; cmd->w = w; cmd->h = h; cmd->rad = 0;
    cmd->color = c;
}

void de_win_round_rect(DeWindow* win, int32_t x, int32_t y, int32_t w, int32_t h, int32_t rad, DeColor c) {
    if (!win || win->cmd_count >= DE_MAX_CMDS) return;
    DeDrawCmd* cmd = &win->cmds[win->cmd_count++];
    cmd->type = DE_CMD_ROUND_RECT;
    cmd->x = x; cmd->y = y; cmd->w = w; cmd->h = h; cmd->rad = rad;
    cmd->color = c;
}

void de_win_text(DeWindow* win, const char* text, int32_t x, int32_t y, DeColor c) {
    if (!win || !text || win->cmd_count >= DE_MAX_CMDS) return;
    DeDrawCmd* cmd = &win->cmds[win->cmd_count++];
    cmd->type = DE_CMD_TEXT;
    cmd->x = x; cmd->y = y; cmd->w = 0; cmd->h = 0; cmd->rad = 0;
    cmd->color = c;
    de_strcpy(cmd->text, text, 64);
}

void de_win_button(DeWindow* win, const char* label, int32_t x, int32_t y, int32_t w, int32_t h,
                   DeColor bg, DeColor fg, int32_t tag, void (*on_click)(DeWindow*, int32_t)) {
    if (!win || win->btn_count >= DE_MAX_BTNS) return;
    DeButton* b = &win->buttons[win->btn_count++];
    b->active = true;
    b->x = x; b->y = y; b->w = w; b->h = h;
    b->color = bg;
    b->text_color = fg;
    b->tag = tag;
    b->on_click = on_click;
    de_strcpy(b->label, label, 32);
}

void de_wm_focus(DeWindowManager* wm, DeWindow* win) {
    if (!wm || !win || !win->in_use) return;
    int idx = -1;
    for (uint32_t i = 0; i < wm->count; i++) {
        if (wm->z_order[i] == win) { idx = (int)i; break; }
    }
    if (idx != -1 && idx < (int)(wm->count - 1)) {
        for (uint32_t i = (uint32_t)idx; i < wm->count - 1; i++) {
            wm->z_order[i] = wm->z_order[i + 1];
        }
        wm->z_order[wm->count - 1] = win;
    }
    wm->focused = win;
}

DeWindow* de_wm_create_window(DeWindowManager* wm, const DeTheme* theme, const char* title,
                              int32_t x, int32_t y, int32_t w, int32_t h, int32_t app_id) {
    if (!wm || wm->count >= DE_MAX_WINDOWS) return 0;
    DeWindow* win = 0;
    for (int i = 0; i < DE_MAX_WINDOWS; i++) {
        if (!wm->pool[i].in_use) { win = &wm->pool[i]; break; }
    }
    if (!win) return 0;

    win->in_use = true;
    win->visible = true;
    win->minimized = false;
    win->maximized = false;
    win->app_id = app_id;

    win->x = x; win->y = y; win->w = w; win->h = h;
    win->saved_x = x; win->saved_y = y; win->saved_w = w; win->saved_h = h;
    win->bg_color = theme->win_bg;
    win->shm_ipc = 0;
    win->shm_id = -1;
    win->child_tid = -1;
    win->last_frame_seq = 0;
    win->last_theme_req_seq = 0;
    win->cmd_count = 0;
    win->btn_count = 0;
    win->on_paint = 0;
    win->on_direct_paint = 0;
    win->on_close = 0;
    de_strcpy(win->title, title, 64);

    wm->z_order[wm->count++] = win;
    wm->focused = win;
    return win;
}

void de_wm_close_window(DeWindowManager* wm, DeWindow* win) {
    if (!wm || !win || !win->in_use) return;
    if (win->shm_ipc) win->shm_ipc->close_req = 1;
    if (win->on_close) win->on_close(win);
    win->in_use = false;
    win->visible = false;

    int idx = -1;
    for (uint32_t i = 0; i < wm->count; i++) {
        if (wm->z_order[i] == win) { idx = (int)i; break; }
    }
    if (idx != -1) {
        for (uint32_t i = (uint32_t)idx; i < wm->count - 1; i++) {
            wm->z_order[i] = wm->z_order[i + 1];
        }
        wm->count--;
    }
    if (wm->drag_win == win) { wm->drag_win = 0; wm->resize_mode = 0; }
    if (wm->focused == win) {
        wm->focused = 0;
        for (int i = (int)wm->count - 1; i >= 0; i--) {
            DeWindow* cand = wm->z_order[i];
            if (cand->visible && !cand->minimized) {
                wm->focused = cand;
                break;
            }
        }
    }
}

void de_wm_send_key(DeWindowManager* wm, int sc) {
    if (!wm || !wm->focused || !wm->focused->in_use) return;
    DeWindow* w = wm->focused;
    if (w->shm_ipc) {
        w->shm_ipc->key_scancode = sc;
        w->shm_ipc->key_seq++;
    }
}

bool de_wm_poll_shm(DeWindowManager* wm, const DeTheme* theme, int* out_req_theme) {
    bool changed = false;
    for (uint32_t i = 0; i < wm->count; i++) {
        DeWindow* w = wm->z_order[i];
        if (!w || !w->in_use || !w->shm_ipc) continue;
        if (w->shm_ipc->frame_seq != w->last_frame_seq) {
            w->last_frame_seq = w->shm_ipc->frame_seq;
            changed = true;
        }
        if (w->shm_ipc->theme_req_seq != w->last_theme_req_seq) {
            w->last_theme_req_seq = w->shm_ipc->theme_req_seq;
            if (out_req_theme) *out_req_theme = (int)w->shm_ipc->req_theme_id;
            changed = true;
        }
        sync_ipc_dims(w, theme);
    }
    return changed;
}

bool de_wm_handle_mouse(DeWindowManager* wm, const DeTheme* theme, int32_t mx, int32_t my,
                        bool left_down, bool left_pressed) {
    bool consumed = false;

    if (left_pressed) {
        for (int i = (int)wm->count - 1; i >= 0; i--) {
            DeWindow* w = wm->z_order[i];
            if (!w || !w->in_use || !w->visible || w->minimized) continue;

            if (mx >= w->x - 6 && mx <= w->x + w->w + 6 && my >= w->y && my <= w->y + w->h + 6) {
                de_wm_focus(wm, w);
                consumed = true;

                bool near_r = (mx >= w->x + w->w - 10);
                bool near_l = (mx <= w->x + 8);
                bool near_b = (my >= w->y + w->h - 10);
                if (my > w->y + theme->title_h && (near_r || near_b || near_l)) {
                    w->maximized = false;
                    wm->drag_win = w;
                    if (near_r && near_b) wm->resize_mode = 3;
                    else if (near_r) wm->resize_mode = 1;
                    else if (near_b) wm->resize_mode = 2;
                    else wm->resize_mode = 4;
                    wm->resize_start_x = w->x;
                    wm->resize_start_w = w->w;
                    wm->resize_start_h = w->h;
                    wm->resize_start_mx = mx;
                    wm->resize_start_my = my;
                    return true;
                }

                if (my <= w->y + theme->title_h) {
                    int32_t cy = w->y + theme->title_h / 2;
                    int32_t c_close = w->x + w->w - 18;
                    int32_t c_min   = w->x + w->w - 38;
                    int32_t c_max   = w->x + w->w - 58;

                    if (mx >= c_close - 8 && mx <= c_close + 8 && my >= cy - 8 && my <= cy + 8) {
                        de_wm_close_window(wm, w);
                        return true;
                    }
                    if (mx >= c_min - 8 && mx <= c_min + 8 && my >= cy - 8 && my <= cy + 8) {
                        w->minimized = true;
                        return true;
                    }
                    if (mx >= c_max - 8 && mx <= c_max + 8 && my >= cy - 8 && my <= cy + 8) {
                        DeRect area = get_work_area(theme);
                        if (!w->maximized) {
                            w->saved_x = w->x; w->saved_y = w->y; w->saved_w = w->w; w->saved_h = w->h;
                            w->x = area.x; w->y = area.y; w->w = area.w; w->h = area.h;
                            w->maximized = true;
                        } else {
                            w->x = w->saved_x; w->y = w->saved_y; w->w = w->saved_w; w->h = w->saved_h;
                            w->maximized = false;
                        }
                        sync_ipc_dims(w, theme);
                        return true;
                    }

                    w->maximized = false;
                    wm->drag_win = w;
                    wm->resize_mode = 0;
                    wm->drag_off_x = mx - w->x;
                    wm->drag_off_y = my - w->y;
                    return true;
                }

                int32_t cx = w->x;
                int32_t cy = w->y + theme->title_h;
                if (w->shm_ipc) {
                    w->shm_ipc->mouse_x = mx - cx;
                    w->shm_ipc->mouse_y = my - cy;
                    w->shm_ipc->mouse_buttons = 1;
                    w->shm_ipc->mouse_seq++;
                    return true;
                }

                for (uint32_t bi = 0; bi < w->btn_count; bi++) {
                    DeButton* b = &w->buttons[bi];
                    if (!b->active) continue;
                    DeRect br = { cx + b->x, cy + b->y, b->w, b->h };
                    if (de_pt_in_rect(mx, my, br)) {
                        if (b->on_click) b->on_click(w, b->tag);
                        return true;
                    }
                }
                return true;
            }
        }
    }

    if (left_down && wm->drag_win) {
        DeWindow* dw = wm->drag_win;
        if (wm->resize_mode != 0) {
            int32_t dx = mx - wm->resize_start_mx;
            int32_t dy = my - wm->resize_start_my;
            if (wm->resize_mode == 1 || wm->resize_mode == 3) {
                int32_t nw = wm->resize_start_w + dx;
                dw->w = (nw < 300) ? 300 : nw;
            }
            if (wm->resize_mode == 2 || wm->resize_mode == 3) {
                int32_t nh = wm->resize_start_h + dy;
                dw->h = (nh < 200) ? 200 : nh;
            }
            if (wm->resize_mode == 4) {
                int32_t nw = wm->resize_start_w - dx;
                if (nw < 300) nw = 300;
                dw->x = wm->resize_start_x + (wm->resize_start_w - nw);
                dw->w = nw;
            }
            sync_ipc_dims(dw, theme);
        } else {
            dw->x = mx - wm->drag_off_x;
            int32_t ny = my - wm->drag_off_y;
            dw->y = (ny < theme->bar_h) ? theme->bar_h : ny;

            if (mx < 24) wm->snap_side = 1;
            else if (mx > SCREEN_W - 24) wm->snap_side = 2;
            else if (my <= theme->bar_h + 8) wm->snap_side = 3;
            else wm->snap_side = 0;
        }
        return true;
    }

    if (!left_down && wm->drag_win) {
        if (wm->snap_side != 0) {
            DeRect area = get_work_area(theme);
            DeWindow* dw = wm->drag_win;
            if (wm->snap_side == 1) {
                dw->x = area.x; dw->y = area.y;
                dw->w = area.w / 2 - 6; dw->h = area.h;
            } else if (wm->snap_side == 2) {
                dw->w = area.w / 2 - 6;
                dw->x = area.x + area.w - dw->w; dw->y = area.y; dw->h = area.h;
            } else if (wm->snap_side == 3) {
                dw->x = area.x; dw->y = area.y; dw->w = area.w; dw->h = area.h;
                dw->maximized = true;
            }
            sync_ipc_dims(dw, theme);
            wm->snap_side = 0;
        }
        wm->drag_win = 0;
        wm->resize_mode = 0;
    }

    return consumed;
}

void de_wm_render(DeWindowManager* wm, const DeTheme* theme, int32_t mx, int32_t my) {
    if (wm->drag_win && wm->snap_side != 0) {
        DeRect area = get_work_area(theme);
        DeRect sr = area;
        if (wm->snap_side == 1) sr.w = area.w / 2 - 6;
        else if (wm->snap_side == 2) { sr.w = area.w / 2 - 6; sr.x = area.x + area.w - sr.w; }
        DeColor sc = DE_RGBA(theme->accent.r, theme->accent.g, theme->accent.b, 55);
        de_gfx_fill_round_rect(sr.x, sr.y, sr.w, sr.h, theme->win_radius, sc);
        de_gfx_stroke_round_rect(sr.x, sr.y, sr.w, sr.h, theme->win_radius, theme->accent);
    }

    for (uint32_t i = 0; i < wm->count; i++) {
        DeWindow* w = wm->z_order[i];
        if (!w || !w->in_use || !w->visible || w->minimized) continue;

        if (w->on_paint) w->on_paint(w, theme);

        bool is_focus = (w == wm->focused);
        int32_t rad = theme->win_radius;

        de_gfx_draw_shadow(w->x, w->y, w->w, w->h, rad, is_focus ? 10 : 5);
        de_gfx_fill_round_rect(w->x, w->y, w->w, w->h, rad, w->bg_color);

        DeColor hdr_c = is_focus ? theme->win_header : theme->win_header_inactive;
        de_gfx_fill_round_rect(w->x, w->y, w->w, theme->title_h, rad, hdr_c);
        de_gfx_fill_rect(w->x, w->y + theme->title_h - rad, w->w, rad, hdr_c);
        de_gfx_fill_rect(w->x, w->y + theme->title_h - 1, w->w, 1, theme->panel_border);

        int32_t cy = w->y + theme->title_h / 2;
        de_gfx_fill_circle(w->x + w->w - 58, cy, 6, theme->btn_max);
        de_gfx_fill_circle(w->x + w->w - 38, cy, 6, theme->btn_min);
        de_gfx_fill_circle(w->x + w->w - 18, cy, 6, theme->btn_close);

        uint32_t tw = de_gfx_measure_text(w->title);
        int32_t tx = w->x + (w->w - (int32_t)tw) / 2;
        if (tx < w->x + 14) tx = w->x + 14;
        de_gfx_draw_text(w->title, tx, w->y + 21,
                         is_focus ? theme->text_primary : theme->text_secondary);

        int32_t client_x = w->x;
        int32_t client_y = w->y + theme->title_h;
        int32_t client_w = w->w;
        int32_t client_h = w->h - theme->title_h;
        de_gfx_set_clip((DeRect){ client_x, client_y, client_w, client_h });

        if (w->shm_ipc && w->shm_ipc->magic == DE_IPC_MAGIC) {
            if (w->shm_ipc->surface_shm_id >= 0 && w->shm_ipc->surface_w > 0 && w->shm_ipc->surface_h > 0) {
                const uint32_t* surf = (const uint32_t*)sys_shm_map(w->shm_ipc->surface_shm_id);
                if (surf) {
                    de_gfx_blit_rgb32(client_x, client_y, (int32_t)w->shm_ipc->surface_w, (int32_t)w->shm_ipc->surface_h, surf, (int32_t)w->shm_ipc->surface_w);
                }
            }
            uint32_t cnt = w->shm_ipc->cmd_count;
            if (cnt > DE_IPC_MAX_CMDS) cnt = DE_IPC_MAX_CMDS;
            for (uint32_t ci = 0; ci < cnt; ci++) {
                DeIpcCmd cmd = w->shm_ipc->cmds[ci];
                DeColor col = DE_RGB(cmd.r, cmd.g, cmd.b);
                if (cmd.type == IPC_CMD_RECT) {
                    de_gfx_fill_rect(client_x + cmd.x, client_y + cmd.y, cmd.w, cmd.h, col);
                } else if (cmd.type == IPC_CMD_TEXT) {
                    de_gfx_draw_text(cmd.text, client_x + cmd.x, client_y + cmd.y, col);
                }
            }
        } else if (w->on_direct_paint) {
            w->on_direct_paint(w, theme, client_x, client_y, client_w, client_h);
        } else {
            for (uint32_t ci = 0; ci < w->cmd_count; ci++) {
                DeDrawCmd* cmd = &w->cmds[ci];
                if (cmd->type == DE_CMD_RECT) {
                    de_gfx_fill_rect(client_x + cmd->x, client_y + cmd->y, cmd->w, cmd->h, cmd->color);
                } else if (cmd->type == DE_CMD_ROUND_RECT) {
                    de_gfx_fill_round_rect(client_x + cmd->x, client_y + cmd->y, cmd->w, cmd->h, cmd->rad, cmd->color);
                } else if (cmd->type == DE_CMD_TEXT) {
                    de_gfx_draw_text(cmd->text, client_x + cmd->x, client_y + cmd->y, cmd->color);
                }
            }

            for (uint32_t bi = 0; bi < w->btn_count; bi++) {
                DeButton* b = &w->buttons[bi];
                if (!b->active) continue;
                int32_t bx = client_x + b->x;
                int32_t by = client_y + b->y;
                bool hov = de_pt_in_rect(mx, my, (DeRect){ bx, by, b->w, b->h });
                DeColor bc = b->color;
                if (hov) {
                    bc.r = (uint8_t)(bc.r + 22 > 255 ? 255 : bc.r + 22);
                    bc.g = (uint8_t)(bc.g + 22 > 255 ? 255 : bc.g + 22);
                    bc.b = (uint8_t)(bc.b + 22 > 255 ? 255 : bc.b + 22);
                }
                de_gfx_fill_round_rect(bx, by, b->w, b->h, 7, bc);
                de_gfx_draw_text(b->label, bx + 12, by + b->h / 2 + 5, b->text_color);
            }
        }

        de_gfx_fill_rect(client_x + client_w - 11, client_y + client_h - 4, 8, 2, DE_RGBA(255, 255, 255, 90));
        de_gfx_fill_rect(client_x + client_w - 4, client_y + client_h - 11, 2, 8, DE_RGBA(255, 255, 255, 90));

        de_gfx_reset_clip();

        DeColor brd = is_focus ? theme->border_active : theme->border_inactive;
        de_gfx_stroke_round_rect(w->x, w->y, w->w, w->h, rad, brd);
    }
}
