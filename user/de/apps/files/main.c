#include "app_gfx.h"
#include "fm_types.h"
#include "fm_vfs.h"
#include "fm_ui.h"

PX_ICON("files");

static FmState g_fm;

static const char sc_normal[128] = {
    [0x02]='1',[0x03]='2',[0x04]='3',[0x05]='4',[0x06]='5',[0x07]='6',[0x08]='7',[0x09]='8',[0x0A]='9',[0x0B]='0',
    [0x0C]='-',[0x0D]='=',[0x10]='q',[0x11]='w',[0x12]='e',[0x13]='r',[0x14]='t',[0x15]='y',[0x16]='u',[0x17]='i',
    [0x18]='o',[0x19]='p',[0x1A]='[',[0x1B]=']',[0x1E]='a',[0x1F]='s',[0x20]='d',[0x21]='f',[0x22]='g',[0x23]='h',
    [0x24]='j',[0x25]='k',[0x26]='l',[0x27]=';',[0x28]='\'',[0x29]='`',[0x2B]='\\',[0x2C]='z',[0x2D]='x',[0x2E]='c',
    [0x2F]='v',[0x30]='b',[0x31]='n',[0x32]='m',[0x33]=',',[0x34]='.',[0x35]='/',[0x39]=' '
};

static const char sc_shift[128] = {
    [0x02]='!',[0x03]='@',[0x04]='#',[0x05]='$',[0x06]='%',[0x07]='^',[0x08]='&',[0x09]='*',[0x0A]='(',[0x0B]=')',
    [0x0C]='_',[0x0D]='+',[0x10]='Q',[0x11]='W',[0x12]='E',[0x13]='R',[0x14]='T',[0x15]='Y',[0x16]='U',[0x17]='I',
    [0x18]='O',[0x19]='P',[0x1A]='{',[0x1B]='}',[0x1E]='A',[0x1F]='S',[0x20]='D',[0x21]='F',[0x22]='G',[0x23]='H',
    [0x24]='J',[0x25]='K',[0x26]='L',[0x27]=':',[0x28]='"',[0x29]='~',[0x2B]='|',[0x2C]='Z',[0x2D]='X',[0x2E]='C',
    [0x2F]='V',[0x30]='B',[0x31]='N',[0x32]='M',[0x33]='<',[0x34]='>',[0x35]='?',[0x39]=' '
};

static const char* place_paths[] = {
    "/", "/apps", "/apps/GUI", "/system", "/drivers", "/config", "/user"
};

static FmPane* active_pane(void) {
    return (g_fm.split_mode && g_fm.active_pane == 1)
        ? &g_fm.right_pane
        : &g_fm.tabs[g_fm.active_tab].pane;
}

static void sync_tab_title(int idx) {
    const char* b = fm_basename(g_fm.tabs[idx].pane.cwd);
    de_strcpy(g_fm.tabs[idx].title, b[0] ? b : "/", 32);
}

static void refresh_active(void) {
    FmPane* p = active_pane();
    fm_pane_refresh(p, g_fm.filter, g_fm.sort_mode, g_fm.sort_desc, g_fm.show_hidden);
    if (!g_fm.split_mode || g_fm.active_pane == 0) sync_tab_title(g_fm.active_tab);
}

static void refresh_all(void) {
    fm_pane_refresh(&g_fm.tabs[g_fm.active_tab].pane, g_fm.filter, g_fm.sort_mode, g_fm.sort_desc, g_fm.show_hidden);
    sync_tab_title(g_fm.active_tab);
    if (g_fm.split_mode) {
        fm_pane_refresh(&g_fm.right_pane, g_fm.filter, g_fm.sort_mode, g_fm.sort_desc, g_fm.show_hidden);
    }
}

static void confirm_modal(void) {
    FmPane* p = active_pane();
    if (g_fm.modal == MODAL_MKDIR && g_fm.modal_input[0]) {
        char path[FM_PATH_MAX];
        fm_join_path(p->cwd, g_fm.modal_input, path, FM_PATH_MAX);
        int rc = fs_mkdir(path);
        de_strcpy(g_fm.status_msg, rc == 0 ? "Folder created" : "mkdir failed", sizeof(g_fm.status_msg));
        refresh_all();
    } else if (g_fm.modal == MODAL_MKFILE && g_fm.modal_input[0]) {
        char path[FM_PATH_MAX];
        fm_join_path(p->cwd, g_fm.modal_input, path, FM_PATH_MAX);
        int rc = fs_write(path, "", 0);
        de_strcpy(g_fm.status_msg, rc >= 0 ? "File created" : "write failed", sizeof(g_fm.status_msg));
        refresh_all();
    } else if (g_fm.modal == MODAL_RENAME && g_fm.modal_input[0]) {
        char dir[FM_PATH_MAX], dst[FM_PATH_MAX];
        fm_parent_path(g_fm.modal_target, dir, FM_PATH_MAX);
        fm_join_path(dir, g_fm.modal_input, dst, FM_PATH_MAX);
        int rc = fm_move_item(g_fm.modal_target, dst);
        de_strcpy(g_fm.status_msg, rc == 0 ? "Renamed" : "Rename failed", sizeof(g_fm.status_msg));
        refresh_all();
    } else if (g_fm.modal == MODAL_CONFIRM_DEL) {
        int rc = fm_remove_recursive(g_fm.modal_target);
        de_strcpy(g_fm.status_msg, rc == 0 ? "Deleted" : "Delete failed", sizeof(g_fm.status_msg));
        refresh_all();
    }
    g_fm.modal = MODAL_NONE;
}

static void do_paste(void) {
    if (g_fm.clip_op == CLIP_NONE || !g_fm.clip_path[0]) return;
    FmPane* p = active_pane();
    char dst[FM_PATH_MAX];
    fm_join_path(p->cwd, fm_basename(g_fm.clip_path), dst, FM_PATH_MAX);

    int rc = (g_fm.clip_op == CLIP_CUT)
        ? fm_move_item(g_fm.clip_path, dst)
        : fm_copy_recursive(g_fm.clip_path, dst);

    if (g_fm.clip_op == CLIP_CUT && rc == 0) {
        g_fm.clip_op = CLIP_NONE;
        g_fm.clip_path[0] = '\0';
    }
    de_strcpy(g_fm.status_msg, rc == 0 ? "Pasted" : "Paste failed", sizeof(g_fm.status_msg));
    refresh_all();
}

static void open_delete_prompt(FmPane* p) {
    if (p->selected < 0 || p->selected >= p->filtered_count) return;
    const FmItem* it = &p->items[p->filtered[p->selected]];
    fm_join_path(p->cwd, it->name, g_fm.modal_target, FM_PATH_MAX);
    g_fm.modal = MODAL_CONFIRM_DEL;
}

static void handle_ctx_action(int act) {
    FmPane* p = active_pane();
    int idx = g_fm.ctx_item;
    g_fm.ctx_open = false;

    if (act == 3) { do_paste(); return; }
    if (idx < 0 || idx >= p->filtered_count) return;

    const FmItem* it = &p->items[p->filtered[idx]];
    char full[FM_PATH_MAX];
    fm_join_path(p->cwd, it->name, full, FM_PATH_MAX);

    switch (act) {
        case 0: fm_open_selected(&g_fm, p, idx); break;
        case 1:
            g_fm.clip_op = CLIP_COPY;
            de_strcpy(g_fm.clip_path, full, FM_PATH_MAX);
            de_strcpy(g_fm.status_msg, "Copied", sizeof(g_fm.status_msg));
            break;
        case 2:
            g_fm.clip_op = CLIP_CUT;
            de_strcpy(g_fm.clip_path, full, FM_PATH_MAX);
            de_strcpy(g_fm.status_msg, "Cut", sizeof(g_fm.status_msg));
            break;
        case 4:
            de_strcpy(g_fm.modal_target, full, FM_PATH_MAX);
            de_strcpy(g_fm.modal_input, it->name, FM_INPUT_MAX);
            g_fm.modal = MODAL_RENAME;
            break;
        case 5:
            fm_duplicate_item(full);
            de_strcpy(g_fm.status_msg, "Duplicated", sizeof(g_fm.status_msg));
            refresh_all();
            break;
        case 6:
            de_strcpy(g_fm.modal_target, full, FM_PATH_MAX);
            g_fm.props_size = it->size;
            g_fm.modal = MODAL_PROPS;
            break;
        case 7:
            de_strcpy(g_fm.modal_target, full, FM_PATH_MAX);
            g_fm.modal = MODAL_CONFIRM_DEL;
            break;
    }
}

static void handle_toolbar(int id) {
    FmPane* p = active_pane();
    g_fm.filter_active = (id == 100);
    switch (id) {
        case 1: fm_pane_back(p); refresh_active(); break;
        case 2: fm_pane_forward(p); refresh_active(); break;
        case 3: fm_pane_up(p); refresh_active(); break;
        case 4: fm_pane_navigate(p, "/", true); refresh_active(); break;
        case 5:
            g_fm.split_mode = !g_fm.split_mode;
            if (g_fm.split_mode) {
                fm_pane_init(&g_fm.right_pane, p->cwd);
                fm_pane_refresh(&g_fm.right_pane, g_fm.filter, g_fm.sort_mode, g_fm.sort_desc, g_fm.show_hidden);
            } else {
                g_fm.active_pane = 0;
            }
            break;
        case 6: g_fm.view_mode = VIEW_ICONS; break;
        case 7: g_fm.view_mode = VIEW_LIST; break;
        case 8: g_fm.view_mode = VIEW_DETAILS; break;
        case 9:
            g_fm.sort_mode = (FmSortMode)((g_fm.sort_mode + 1) % 3);
            fm_pane_apply_filter(p, g_fm.filter, g_fm.sort_mode, g_fm.sort_desc, g_fm.show_hidden);
            de_strcpy(g_fm.status_msg,
                      g_fm.sort_mode == SORT_NAME ? "Sort: Name" :
                      (g_fm.sort_mode == SORT_TYPE ? "Sort: Type" : "Sort: Size"),
                      sizeof(g_fm.status_msg));
            break;
        case 10: g_fm.show_info = !g_fm.show_info; break;
        case 11: g_fm.modal_input[0] = '\0'; g_fm.modal = MODAL_MKDIR; break;
        case 12: g_fm.modal_input[0] = '\0'; g_fm.modal = MODAL_MKFILE; break;
        case 13: open_delete_prompt(p); break;
        case 14: refresh_all(); de_strcpy(g_fm.status_msg, "Refreshed", sizeof(g_fm.status_msg)); break;
    }
}

static bool handle_modal_click(int32_t mx, int32_t my, int32_t w, int32_t h) {
    int32_t mw = (g_fm.modal == MODAL_PREVIEW) ? 460 : 340;
    int32_t mh = (g_fm.modal == MODAL_PREVIEW) ? 280 : (g_fm.modal == MODAL_PROPS ? 190 : 136);
    if (mw > w - 20) mw = w - 20;
    if (mh > h - 20) mh = h - 20;
    int32_t bx = (w - mw) / 2;
    int32_t by = (h - mh) / 2;

    if (mx >= bx + mw - 82 && mx <= bx + mw - 14 && my >= by + mh - 38 && my <= by + mh - 12) {
        g_fm.modal = MODAL_NONE;
        return true;
    }
    if (g_fm.modal != MODAL_PREVIEW && g_fm.modal != MODAL_PROPS) {
        if (mx >= bx + mw - 156 && mx <= bx + mw - 90 && my >= by + mh - 38 && my <= by + mh - 12) {
            confirm_modal();
            return true;
        }
    }
    return true;
}

static bool handle_mouse_press(DeWindowIpc* ipc, int32_t mx, int32_t my, uint8_t btns) {
    int32_t w = ipc->win_w;
    int32_t h = ipc->win_h;

    if (g_fm.modal != MODAL_NONE) {
        return handle_modal_click(mx, my, w, h);
    }

    if (g_fm.ctx_open) {
        int act = fm_ui_ctx_hit(&g_fm, mx, my);
        if (act >= 0) {
            handle_ctx_action(act);
            return true;
        }
        g_fm.ctx_open = false;
    }

    int tb = fm_ui_toolbar_hit(mx, my, w);
    if (tb > 0) {
        handle_toolbar(tb);
        return true;
    }

    bool close_tab = false, new_tab = false;
    int ti = fm_ui_tab_hit(&g_fm, mx, my, w, &close_tab, &new_tab);
    if (new_tab && g_fm.tab_count < FM_MAX_TABS) {
        int nt = g_fm.tab_count++;
        fm_pane_init(&g_fm.tabs[nt].pane, active_pane()->cwd);
        fm_pane_refresh(&g_fm.tabs[nt].pane, g_fm.filter, g_fm.sort_mode, g_fm.sort_desc, g_fm.show_hidden);
        sync_tab_title(nt);
        g_fm.active_tab = nt;
        g_fm.active_pane = 0;
        return true;
    }
    if (ti >= 0) {
        if (close_tab && g_fm.tab_count > 1) {
            for (int k = ti; k < g_fm.tab_count - 1; k++) g_fm.tabs[k] = g_fm.tabs[k + 1];
            g_fm.tab_count--;
            if (g_fm.active_tab >= g_fm.tab_count) g_fm.active_tab = g_fm.tab_count - 1;
        } else {
            g_fm.active_tab = ti;
            g_fm.active_pane = 0;
        }
        return true;
    }

    int sb = fm_ui_sidebar_hit(mx, my);
    if (sb >= 0) {
        FmPane* p = active_pane();
        fm_pane_navigate(p, place_paths[sb], true);
        refresh_active();
        return true;
    }

    char cpath[FM_PATH_MAX];
    if (fm_ui_crumb_hit(active_pane(), mx, my, w, g_fm.show_info, cpath, FM_PATH_MAX)) {
        fm_pane_navigate(active_pane(), cpath, true);
        refresh_active();
        return true;
    }

    int32_t vx = FM_SIDEBAR_W + 6;
    int32_t vy = FM_TOOLBAR_H + FM_TABS_H + FM_CRUMB_H;
    int32_t vw = w - vx - (g_fm.show_info ? FM_INFO_W + 6 : 6);
    int32_t vh = h - vy - FM_STATUS_H - 4;

    int hit_pane = 0;
    int hit_item = -1;
    if (g_fm.split_mode && vw > 240) {
        int32_t lw = (vw - 6) / 2;
        int32_t rw = vw - lw - 6;
        if (mx >= vx && mx < vx + lw) {
            hit_pane = 0;
            hit_item = fm_ui_pane_item_hit(&g_fm, &g_fm.tabs[g_fm.active_tab].pane, vx, vy, lw, vh, mx, my);
        } else if (mx >= vx + lw + 6 && mx < vx + lw + 6 + rw) {
            hit_pane = 1;
            hit_item = fm_ui_pane_item_hit(&g_fm, &g_fm.right_pane, vx + lw + 6, vy, rw, vh, mx, my);
        }
    } else {
        hit_item = fm_ui_pane_item_hit(&g_fm, &g_fm.tabs[g_fm.active_tab].pane, vx, vy, vw, vh, mx, my);
    }

    g_fm.active_pane = hit_pane;
    FmPane* p = active_pane();
    p->selected = hit_item;

    if (btns & MOUSE_RIGHT) {
        g_fm.ctx_open = true;
        g_fm.ctx_x = (mx + 140 > w) ? (w - 142) : mx;
        g_fm.ctx_y = (my + 204 > h) ? (h - 206) : my;
        g_fm.ctx_item = hit_item;
        return true;
    }

    uint64_t now = sys_get_ticks();
    if (hit_item >= 0 &&
        g_fm.last_click_item == hit_item &&
        g_fm.last_click_pane == hit_pane &&
        (now - g_fm.last_click_tick) <= 45) {
        fm_open_selected(&g_fm, p, hit_item);
        g_fm.last_click_item = -1;
    } else {
        g_fm.last_click_tick = now;
        g_fm.last_click_item = hit_item;
        g_fm.last_click_pane = hit_pane;
    }
    return true;
}

static bool handle_key(int32_t sc) {
    if (sc == 0x2A || sc == 0x36) { g_fm.shift_down = true; return false; }
    if (sc == 0xAA || sc == 0xB6) { g_fm.shift_down = false; return false; }
    if (sc & 0x80) return false;

    if (sc == 0x01) { /* Esc */
        g_fm.ctx_open = false;
        g_fm.modal = MODAL_NONE;
        g_fm.filter_active = false;
        return true;
    }

    if (g_fm.modal == MODAL_MKDIR || g_fm.modal == MODAL_MKFILE || g_fm.modal == MODAL_RENAME) {
        int len = de_strlen(g_fm.modal_input);
        if (sc == 0x1C) { confirm_modal(); return true; }
        if (sc == 0x0E) {
            if (len > 0) g_fm.modal_input[len - 1] = '\0';
            return true;
        }
        if (sc >= 0 && sc < 128) {
            char ch = g_fm.shift_down ? sc_shift[sc] : sc_normal[sc];
            if (ch && len + 1 < FM_INPUT_MAX) {
                g_fm.modal_input[len] = ch;
                g_fm.modal_input[len + 1] = '\0';
                return true;
            }
        }
        return false;
    }

    if (g_fm.modal == MODAL_CONFIRM_DEL) {
        if (sc == 0x1C) { confirm_modal(); return true; }
        return false;
    }

    if (g_fm.filter_active) {
        int len = de_strlen(g_fm.filter);
        if (sc == 0x0E && len > 0) {
            g_fm.filter[len - 1] = '\0';
            fm_pane_apply_filter(active_pane(), g_fm.filter, g_fm.sort_mode, g_fm.sort_desc, g_fm.show_hidden);
            return true;
        }
        if (sc >= 0 && sc < 128) {
            char ch = g_fm.shift_down ? sc_shift[sc] : sc_normal[sc];
            if (ch && len + 1 < FM_FILTER_MAX) {
                g_fm.filter[len] = ch;
                g_fm.filter[len + 1] = '\0';
                fm_pane_apply_filter(active_pane(), g_fm.filter, g_fm.sort_mode, g_fm.sort_desc, g_fm.show_hidden);
                return true;
            }
        }
        return false;
    }

    FmPane* p = active_pane();
    if (sc == 0x0E) { /* Backspace -> Вверх */
        fm_pane_up(p);
        refresh_active();
        return true;
    }
    if (sc == 0x1C && p->selected >= 0) { /* Enter -> Открыть */
        fm_open_selected(&g_fm, p, p->selected);
        return true;
    }
    if (sc == 0x53 && p->selected >= 0) { /* Удаление */
        open_delete_prompt(p);
        return true;
    }
    if (sc == 0x48 && p->filtered_count > 0) { /* Вверх */
        p->selected = (p->selected > 0) ? (p->selected - 1) : 0;
        return true;
    }
    if (sc == 0x50 && p->filtered_count > 0) { /* Вниз */
        p->selected = (p->selected + 1 < p->filtered_count) ? (p->selected + 1) : (p->filtered_count - 1);
        return true;
    }
    return false;
}

int main(int argc, char** argv) {
    DeWindowIpc* ipc = app_connect_ipc(argc, argv, 920, 580, "Dolphin - Files");
    if (!ipc) return 1;

    app_font_init();

    g_fm.tab_count = 1;
    g_fm.active_tab = 0;
    g_fm.view_mode = VIEW_DETAILS;
    g_fm.sort_mode = SORT_NAME;
    g_fm.show_info = true;
    fm_pane_init(&g_fm.tabs[0].pane, "/");
    refresh_all();

    int32_t last_w = ipc->win_w, last_h = ipc->win_h;
    uint32_t last_mseq = ipc->mouse_seq;
    fm_ui_render(ipc, &g_fm);

    while (!ipc->close_req) {
        bool dirty = false;
        if (ipc->win_w != last_w || ipc->win_h != last_h) {
            last_w = ipc->win_w;
            last_h = ipc->win_h;
            dirty = true;
        }

        if (ipc->ev_read_idx != ipc->ev_write_idx) {
            while (ipc->ev_read_idx != ipc->ev_write_idx) {
                uint32_t idx = ipc->ev_read_idx % 64;
                uint8_t type = ipc->ev_ring[idx].type;
                uint8_t btns = ipc->ev_ring[idx].buttons;
                int16_t mx = ipc->ev_ring[idx].x;
                int16_t my = ipc->ev_ring[idx].y;
                int32_t sc = ipc->ev_ring[idx].scancode;
                ipc->ev_read_idx++;

                if (type == 1) {
                    if (handle_mouse_press(ipc, mx, my, btns)) dirty = true;
                } else if (type == 4) {
                    if (handle_key(sc)) dirty = true;
                } else if (type == 5) {
                    FmPane* p = active_pane();
                    p->scroll -= sc;
                    if (p->scroll < 0) p->scroll = 0;
                    dirty = true;
                }
            }
            last_mseq = ipc->mouse_seq;
        } else if (ipc->mouse_seq != last_mseq) {
            last_mseq = ipc->mouse_seq;
            if (handle_mouse_press(ipc, ipc->mouse_x, ipc->mouse_y, (uint8_t)ipc->mouse_buttons))
                dirty = true;
        }

        if (dirty) fm_ui_render(ipc, &g_fm);
        sys_yield();
    }
    return 0;
}
