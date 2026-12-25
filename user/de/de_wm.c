#define PX_USER_GFX
#include "px.h"
#include "de_wm.h"
#include "de_gfx.h"
#include "de_posix_sock.h"

static DeWmRegistry* g_wm_reg = 0;
static int g_wm_reg_id = -1;


static void wm_dbg_str(const char* str) {
    while (str && *str) {
        syscall3(SYS_IO_OUT, 0x3F8, 1, (uint64_t)(uint8_t)*str++);
    }
}


static void wm_dbg_int(int32_t v) {
    char b[16];
    int i = 0;
    if (v < 0) { wm_dbg_str("-"); v = -v; }
    if (v == 0) { wm_dbg_str("0"); return; }
    while (v > 0 && i < 15) { b[i++] = (char)('0' + (v % 10)); v /= 10; }
    while (i > 0) {
        char ch[2] = { b[--i], 0 };
        wm_dbg_str(ch);
    }
}

static void wm_sock_send(int fd, const PxProtoMsg* msg) {
    if (fd < 0 || !msg) return;
    PxIoVec iov;
    iov.iov_base = (uint64_t)msg;
    iov.iov_len = sizeof(PxProtoMsg);
    PxMsgHdr hdr;
    hdr.msg_name = 0;
    hdr.msg_namelen = 0;
    hdr.__pad1 = 0;
    hdr.msg_iov = (uint64_t)&iov;
    hdr.msg_iovlen = 1;
    hdr.msg_control = 0;
    hdr.msg_controllen = 0;
    hdr.msg_flags = 0;
    hdr.__pad2 = 0;
    px_sendmsg(fd, &hdr, PX_MSG_DONTWAIT);
}

static DeWindow* wm_find_by_sock(DeWindowManager* wm, int fd, uint32_t win_id) {
    if (!wm || fd < 0) return 0;
    for (int i = 0; i < DE_MAX_WINDOWS; i++) {
        DeWindow* w = &wm->pool[i];
        if (w->in_use && w->sock_fd == fd && w->client_win_id == win_id) return w;
    }
    return 0;
}

static void wm_init_socket_server(DeWindowManager* wm) {
    wm->listen_fd = -1;
    wm->clip_text[0] = '\0';
    for (int i = 0; i < DE_MAX_WINDOWS; i++) wm->client_fds[i] = -1;

    int lfd = px_socket(PX_AF_UNIX, PX_SOCK_STREAM | PX_SOCK_NONBLOCK, 0);
    if (lfd < 0) { wm_dbg_str("[de_wm] px_socket FAILED\n"); return; }

    PxSockAddrUn addr;
    addr.sun_family = PX_AF_UNIX;
    for (int i = 0; i < 108; i++) addr.sun_path[i] = 0;
    const char* name = PX_SOCK_ABSTRACT;
    for (int i = 0; i < PX_SOCK_ABSTRACT_LEN; i++) addr.sun_path[i] = name[i];

    if (px_bind(lfd, &addr, (uint64_t)(2 + PX_SOCK_ABSTRACT_LEN)) != 0 || px_listen(lfd, 8) != 0) {
        wm_dbg_str("[de_wm] AF_UNIX bind/listen FAILED\n");
        px_close(lfd);
        return;
    }
    wm->listen_fd = lfd;
    wm_dbg_str("[de_wm] AF_UNIX listen OK\n");
}


static void init_wm_registry(void) {
    if (g_wm_reg) return;
    int id = sys_shm_alloc_flags(4096, SHM_FLAG_PUBLIC);
    if (id < 0) return;
    DeWmRegistry* r = (DeWmRegistry*)sys_shm_map(id);
    if (!r) return;
    r->magic = DE_WM_REG_MAGIC;
    r->req_seq = 0;
    r->ack_seq = 0;
    r->req_w = 640;
    r->req_h = 420;
    r->req_pid = -1;
    r->resp_shm_id = -1;
    r->req_title[0] = '\0';
    r->req_flags = 0;
    r->req_x = -1;
    r->req_y = -1;
    r->clip_seq = 0;
    r->clip_len = 0;
    r->clip_text[0] = '\0';
    g_wm_reg = r;
    g_wm_reg_id = id;

    char buf[16];
    de_itoa(id, buf);
    fs_write(DE_WM_REG_PATH, buf, (uint64_t)de_strlen(buf));
}

static DeRect get_work_area(const DeTheme* theme) {
    DeRect r;
    r.x = 12;
    r.y = theme->bar_h + 10;
    r.w = SCREEN_W - 24;
    r.h = SCREEN_H - theme->bar_h - theme->dock_h - 30;
    return r;
}

static void sync_ipc_dims(DeWindow* w, const DeTheme* theme) {
    if (!w) return;
    int32_t th = (w->flags & DE_WIN_FLAG_FRAMELESS) ? 0 : theme->title_h;
    int32_t cw = w->w;
    int32_t ch = w->h - th;
    if (cw < 100) cw = 100;
    if (ch < 80) ch = 80;
    if (w->sock_fd >= 0) {
        int32_t cy = w->y + th;
        if (w->x != w->last_sent_x || cy != w->last_sent_y || cw != w->last_sent_w || ch != w->last_sent_h) {
            w->last_sent_x = w->x;
            w->last_sent_y = cy;
            w->last_sent_w = cw;
            w->last_sent_h = ch;
            PxProtoMsg m;
            for (uint32_t i = 0; i < sizeof(m); i++) ((uint8_t*)&m)[i] = 0;
            m.magic = PX_PROTO_MAGIC;
            m.type = PX_S2C_CONFIGURE;
            m.win_id = w->client_win_id;
            m.x = w->x;
            m.y = cy;
            m.w = cw;
            m.h = ch;
            wm_sock_send(w->sock_fd, &m);
        }
    }
    if (!w->shm_ipc) return;
    w->shm_ipc->win_x = w->x;
    w->shm_ipc->win_y = w->y + th;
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
    wm->free_ipc_count = 0;
    init_wm_registry();
    wm_init_socket_server(wm);
    for (int i = 0; i < DE_MAX_WINDOWS; i++) {
        wm->reap_tids[i] = -1;
        wm->reap_shm_ids[i] = -1;
        wm->free_ipc_shm[i] = -1;
        wm->pool[i].in_use = false;
        wm->pool[i].shm_ipc = 0;
        wm->pool[i].shm_id = -1;
        wm->z_order[i] = 0;
    }
}

int de_wm_alloc_ipc_shm(DeWindowManager* wm) {
    if (wm && wm->free_ipc_count > 0) {
        return wm->free_ipc_shm[--wm->free_ipc_count];
    }
    return sys_shm_alloc_flags(DE_IPC_SHM_SIZE, SHM_FLAG_PUBLIC);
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
    DeWindow* prev = wm->focused;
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
    if (prev && prev != win && prev->in_use && prev->sock_fd >= 0) {
        PxProtoMsg m;
        for (uint32_t i = 0; i < sizeof(m); i++) ((uint8_t*)&m)[i] = 0;
        m.magic = PX_PROTO_MAGIC;
        m.type = PX_S2C_FOCUS;
        m.win_id = prev->client_win_id;
        m.param = 0;
        wm_sock_send(prev->sock_fd, &m);
    }
    if (win->sock_fd >= 0 && prev != win) {
        PxProtoMsg m;
        for (uint32_t i = 0; i < sizeof(m); i++) ((uint8_t*)&m)[i] = 0;
        m.magic = PX_PROTO_MAGIC;
        m.type = PX_S2C_FOCUS;
        m.win_id = win->client_win_id;
        m.param = 1;
        wm_sock_send(win->sock_fd, &m);
    }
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
    win->flags = 0;

    win->x = x; win->y = y; win->w = w; win->h = h;
    win->saved_x = x; win->saved_y = y; win->saved_w = w; win->saved_h = h;
    win->bg_color = theme->win_bg;
    win->sock_fd = -1;
    win->client_win_id = 0;
    win->surface_memfd = -1;
    win->surface_w = 0;
    win->surface_h = 0;
    win->surface_map_len = 0;
    win->surface_dirty = false;
    win->dmg_x = 0; win->dmg_y = 0; win->dmg_w = 0; win->dmg_h = 0;
    win->last_sent_x = 0; win->last_sent_y = 0; win->last_sent_w = 0; win->last_sent_h = 0;
    win->shm_ipc = 0;
    win->shm_id = -1;
    win->child_tid = -1;
    win->last_frame_seq = 0;
    win->last_theme_req_seq = 0;
    win->last_geom_req_seq = 0;
    win->cached_surface_shm_id = -1;
    win->cached_surface_ptr = 0;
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
    if (win->sock_fd >= 0) {
        PxProtoMsg m;
        for (uint32_t i = 0; i < sizeof(m); i++) ((uint8_t*)&m)[i] = 0;
        m.magic = PX_PROTO_MAGIC;
        m.type = PX_S2C_CLOSE;
        m.win_id = win->client_win_id;
        wm_sock_send(win->sock_fd, &m);
    }
    if (win->surface_memfd >= 0) {
        if (win->cached_surface_ptr && win->surface_map_len > 0) {
            px_munmap((void*)win->cached_surface_ptr, win->surface_map_len);
        }
        px_close(win->surface_memfd);
        win->surface_memfd = -1;
        win->surface_map_len = 0;
    }
    win->sock_fd = -1;
    win->surface_dirty = false;
    if (win->shm_ipc) win->shm_ipc->close_req = 1;
    if (win->child_tid >= 0) {
        for (int i = 0; i < DE_MAX_WINDOWS; i++) {
            if (wm->reap_tids[i] < 0) {
                wm->reap_tids[i] = win->child_tid;
                wm->reap_shm_ids[i] = win->shm_id;
                break;
            }
        }
        win->child_tid = -1;
    } else if (win->shm_id >= 0 && wm->free_ipc_count < DE_MAX_WINDOWS) {
        wm->free_ipc_shm[wm->free_ipc_count++] = win->shm_id;
    }
    if (win->on_close) win->on_close(win);
    win->sock_fd = -1;
    win->client_win_id = 0;
    win->surface_memfd = -1;
    win->surface_w = 0;
    win->surface_h = 0;
    win->surface_map_len = 0;
    win->surface_dirty = false;
    win->dmg_x = 0; win->dmg_y = 0; win->dmg_w = 0; win->dmg_h = 0;
    win->last_sent_x = 0; win->last_sent_y = 0; win->last_sent_w = 0; win->last_sent_h = 0;
    win->shm_ipc = 0;
    win->shm_id = -1;
    win->cached_surface_ptr = 0;
    win->cached_surface_shm_id = -1;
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
    if (w->sock_fd >= 0) {
        PxProtoMsg m;
        for (uint32_t i = 0; i < sizeof(m); i++) ((uint8_t*)&m)[i] = 0;
        m.magic = PX_PROTO_MAGIC;
        m.type = PX_S2C_KEY;
        m.win_id = w->client_win_id;
        m.param = sc;
        wm_sock_send(w->sock_fd, &m);
    } else if (w->shm_ipc) {
        uint32_t wi = w->shm_ipc->ev_write_idx & 63u;
        w->shm_ipc->ev_ring[wi].type = 4;
        w->shm_ipc->ev_ring[wi].buttons = 0;
        w->shm_ipc->ev_ring[wi].x = 0;
        w->shm_ipc->ev_ring[wi].y = 0;
        w->shm_ipc->ev_ring[wi].scancode = sc;
        w->shm_ipc->ev_write_idx++;
        w->shm_ipc->key_scancode = sc;
        w->shm_ipc->key_seq++;
    }
}

bool de_wm_poll_shm(DeWindowManager* wm, const DeTheme* theme, int* out_req_theme) {
    bool changed = false;
    if (g_wm_reg && g_wm_reg->req_seq != g_wm_reg->ack_seq) {
        uint32_t rflags = g_wm_reg->req_flags;
        int32_t min_w = (rflags & DE_WIN_FLAG_FRAMELESS) ? 32 : 120;
        int32_t min_h = (rflags & DE_WIN_FLAG_FRAMELESS) ? 24 : 80;
        int32_t rw = g_wm_reg->req_w >= min_w ? g_wm_reg->req_w : 540;
        int32_t rh = g_wm_reg->req_h >= min_h ? g_wm_reg->req_h : 360;
        if (rw > SCREEN_W - 40) rw = SCREEN_W - 40;
        if (rh > SCREEN_H - theme->bar_h - theme->dock_h - 40) rh = SCREEN_H - theme->bar_h - theme->dock_h - 40;
        int32_t rx = (g_wm_reg->req_x >= 0) ? g_wm_reg->req_x : (180 + (int32_t)(wm->count * 32));
        int32_t ry = (g_wm_reg->req_y >= 0) ? g_wm_reg->req_y : (theme->bar_h + 40 + (int32_t)(wm->count * 24));
        int32_t th = (rflags & DE_WIN_FLAG_FRAMELESS) ? 0 : theme->title_h;
        const char* title = g_wm_reg->req_title[0] ? g_wm_reg->req_title : "Application";

        int shm_id = de_wm_alloc_ipc_shm(wm);
        DeWindowIpc* ipc = (shm_id >= 0) ? (DeWindowIpc*)sys_shm_map(shm_id) : 0;
        DeWindow* win = (ipc) ? de_wm_create_window(wm, theme, title, rx, ry, rw, rh + th, 100 + (int)wm->count) : 0;
        if (win && ipc) {
            win->flags = rflags;
            ipc->magic = DE_IPC_MAGIC;
            ipc->win_x = rx;
            ipc->win_y = ry + th;
            ipc->win_w = rw;
            ipc->win_h = rh;
            ipc->req_win_x = rx;
            ipc->req_win_y = ry;
            ipc->req_win_w = rw;
            ipc->req_win_h = rh;
            ipc->geom_req_seq = 0;
            ipc->mouse_x = 0; ipc->mouse_y = 0; ipc->mouse_buttons = 0; ipc->mouse_seq = 0;
            ipc->key_scancode = 0; ipc->key_seq = 0;
            ipc->close_req = 0;
            ipc->theme_id = (uint32_t)theme->id;
            ipc->accent_rgb = ((uint32_t)theme->accent.r << 16) | ((uint32_t)theme->accent.g << 8) | theme->accent.b;
            ipc->frame_seq = 0; ipc->req_theme_id = 0; ipc->theme_req_seq = 0;
            ipc->surface_shm_id = -1; ipc->surface_w = 0; ipc->surface_h = 0;
            ipc->damage_x = 0; ipc->damage_y = 0; ipc->damage_w = 0; ipc->damage_h = 0;
            ipc->ev_write_idx = 0; ipc->ev_read_idx = 0;
            ipc->cmd_count = 0;
            win->shm_ipc = ipc;
            win->shm_id = shm_id;
            win->child_tid = (rflags & DE_WIN_FLAG_FRAMELESS) ? -1 : g_wm_reg->req_pid;
            g_wm_reg->resp_shm_id = shm_id;
            changed = true;
        } else {
            g_wm_reg->resp_shm_id = -1;
        }
        g_wm_reg->ack_seq = g_wm_reg->req_seq;
    }
    int has_reap = 0;
    for (int i = 0; i < DE_MAX_WINDOWS; i++) {
        if (wm->reap_tids[i] >= 0) { has_reap = 1; break; }
    }
    static uint32_t reap_poll_div = 0;
    reap_poll_div++;
    if (has_reap || (reap_poll_div & 31u) == 0) {
        PxTaskInfo list[128];
        int cnt = sys_ps(list, 128);
        if (cnt >= 0) {
            for (int k = 0; k < cnt; k++) {
                if (list[k].state == 2 && list[k].is_user) {
                    sys_wait(list[k].id);
                }
            }
        }
        if (cnt >= 0 && has_reap) for (int i = 0; i < DE_MAX_WINDOWS; i++) {
            int tid = wm->reap_tids[i];
            if (tid < 0) continue;
            int found = 0, zombie = 0;
            for (int k = 0; k < cnt; k++) {
                if (list[k].id == tid) {
                    found = 1;
                    if (list[k].state == 2) zombie = 1;
                    break;
                }
            }
            if (!found || zombie) {
                if (zombie) sys_wait(tid);
                wm->reap_tids[i] = -1;
                if (wm->reap_shm_ids[i] >= 0 && wm->free_ipc_count < DE_MAX_WINDOWS) {
                    wm->free_ipc_shm[wm->free_ipc_count++] = wm->reap_shm_ids[i];
                }
                wm->reap_shm_ids[i] = -1;
            }
        }
    }
    for (int i = (int)wm->count - 1; i >= 0; i--) {
        DeWindow* w = wm->z_order[i];
        if (!w || !w->in_use || !w->shm_ipc) continue;
        if (w->shm_ipc->close_req == 2) {
            w->child_tid = -1;
            de_wm_close_window(wm, w);
            changed = true;
            continue;
        }
        if (w->shm_ipc->frame_seq != w->last_frame_seq) {
            bool is_top_surface = (i == (int)wm->count - 1) && w->visible && !w->minimized &&
                                  w->shm_ipc->surface_shm_id >= 0 &&
                                  w->shm_ipc->surface_w > 0 && w->shm_ipc->surface_h > 0;
            if (!is_top_surface) {
                w->last_frame_seq = w->shm_ipc->frame_seq;
                changed = true;
            }
        }
        if (w->shm_ipc->geom_req_seq != w->last_geom_req_seq) {
            w->last_geom_req_seq = w->shm_ipc->geom_req_seq;
            int32_t th = (w->flags & DE_WIN_FLAG_FRAMELESS) ? 0 : theme->title_h;
            if ((w->flags & DE_WIN_FLAG_FRAMELESS) && (w->shm_ipc->req_win_x > 0 || w->shm_ipc->req_win_y > 0)) {
                w->x = w->shm_ipc->req_win_x;
                w->y = w->shm_ipc->req_win_y;
            }
            if (w->shm_ipc->req_win_w >= 64) w->w = w->shm_ipc->req_win_w;
            if (w->shm_ipc->req_win_h >= 32) w->h = w->shm_ipc->req_win_h + th;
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

static void push_mouse_ev(DeWindow* w, const DeTheme* theme, uint8_t type, uint8_t btns, int32_t mx, int32_t my, int32_t sc_or_wheel) {
    if (!w) return;
    int32_t th = (w->flags & DE_WIN_FLAG_FRAMELESS) ? 0 : theme->title_h;
    int16_t lx = (int16_t)(mx - w->x);
    int16_t ly = (int16_t)(my - (w->y + th));
    if (w->sock_fd >= 0) {
        PxProtoMsg m;
        for (uint32_t i = 0; i < sizeof(m); i++) ((uint8_t*)&m)[i] = 0;
        m.magic = PX_PROTO_MAGIC;
        m.type = PX_S2C_MOUSE;
        m.flags = type;
        m.win_id = w->client_win_id;
        m.x = lx;
        m.y = ly;
        m.w = (int32_t)btns;
        m.param = sc_or_wheel;
        wm_sock_send(w->sock_fd, &m);
        return;
    }
    if (!w->shm_ipc) return;
    uint32_t wi = w->shm_ipc->ev_write_idx & 63u;
    w->shm_ipc->ev_ring[wi].type = type;
    w->shm_ipc->ev_ring[wi].buttons = btns;
    w->shm_ipc->ev_ring[wi].x = lx;
    w->shm_ipc->ev_ring[wi].y = ly;
    w->shm_ipc->ev_ring[wi].scancode = sc_or_wheel;
    w->shm_ipc->ev_write_idx++;
    w->shm_ipc->mouse_x = lx;
    w->shm_ipc->mouse_y = ly;
    w->shm_ipc->mouse_buttons = btns;
    w->shm_ipc->mouse_seq++;
}

bool de_wm_handle_mouse(DeWindowManager* wm, const DeTheme* theme, int32_t mx, int32_t my,
                        uint32_t buttons, uint32_t prev_buttons, int32_t wheel, bool mouse_moved) {
    bool consumed = false;
    bool left_down = (buttons & MOUSE_LEFT) != 0;
    bool left_pressed = left_down && !(prev_buttons & MOUSE_LEFT);
    uint32_t any_pressed = (buttons & ~prev_buttons) & 0x07u;
    uint32_t any_released = (prev_buttons & ~buttons) & 0x07u;

    if (wheel != 0) {
        DeWindow* target = 0;
        for (int i = (int)wm->count - 1; i >= 0; i--) {
            DeWindow* w = wm->z_order[i];
            if (w && w->in_use && w->visible && !w->minimized &&
                mx >= w->x && mx < w->x + w->w && my >= w->y && my < w->y + w->h) {
                target = w;
                break;
            }
        }
        if (!target) target = wm->focused;
        if (target && (target->sock_fd >= 0 || target->shm_ipc)) {
            push_mouse_ev(target, theme, 5, (uint8_t)(buttons & 0x07u), mx, my, wheel);
            consumed = true;
        }
    }

    if (any_pressed) {
        for (int i = (int)wm->count - 1; i >= 0; i--) {
            DeWindow* w = wm->z_order[i];
            if (!w || !w->in_use || !w->visible || w->minimized) continue;

            if (mx >= w->x - 6 && mx <= w->x + w->w + 6 && my >= w->y && my <= w->y + w->h + 6) {
                de_wm_focus(wm, w);
                consumed = true;
                int32_t th = (w->flags & DE_WIN_FLAG_FRAMELESS) ? 0 : theme->title_h;

                if (left_pressed && th > 0) {
                    bool near_r = (mx >= w->x + w->w - 10);
                    bool near_l = (mx <= w->x + 8);
                    bool near_b = (my >= w->y + w->h - 10);
                    if (my > w->y + th && (near_r || near_b || near_l)) {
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

                    if (my <= w->y + th) {
                        int32_t cy = w->y + th / 2;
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
                }

                if ((w->sock_fd >= 0 || w->shm_ipc) && my >= w->y + th) {
                    push_mouse_ev(w, theme, 1, (uint8_t)(buttons & 0x07u), mx, my, (int32_t)any_pressed);
                    return true;
                }

                if (left_pressed) {
                    int32_t cx = w->x;
                    int32_t cy = w->y + th;
                    for (uint32_t bi = 0; bi < w->btn_count; bi++) {
                        DeButton* b = &w->buttons[bi];
                        if (!b->active) continue;
                        DeRect br = { cx + b->x, cy + b->y, b->w, b->h };
                        if (de_pt_in_rect(mx, my, br)) {
                            if (b->on_click) b->on_click(w, b->tag);
                            return true;
                        }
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

    if (any_released && wm->focused && wm->focused->in_use && (wm->focused->sock_fd >= 0 || wm->focused->shm_ipc)) {
        push_mouse_ev(wm->focused, theme, 2, (uint8_t)(buttons & 0x07u), mx, my, (int32_t)any_released);
        consumed = true;
    }

    if (mouse_moved && wm->focused && wm->focused->in_use && (wm->focused->sock_fd >= 0 || wm->focused->shm_ipc) && !wm->drag_win) {
        DeWindow* fw = wm->focused;
        int32_t th = (fw->flags & DE_WIN_FLAG_FRAMELESS) ? 0 : theme->title_h;
        if (mx >= fw->x && mx < fw->x + fw->w && my >= fw->y + th && my < fw->y + fw->h) {
            push_mouse_ev(fw, theme, 3, (uint8_t)(buttons & 0x07u), mx, my, 0);
        }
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

        bool frameless = (w->flags & DE_WIN_FLAG_FRAMELESS) != 0;
        int32_t th = frameless ? 0 : theme->title_h;
        int32_t eff_rad = frameless ? 4 : rad;

        de_gfx_draw_shadow(w->x, w->y, w->w, w->h, eff_rad, is_focus ? 10 : 5);
        de_gfx_fill_round_rect(w->x, w->y, w->w, w->h, eff_rad, w->bg_color);

        if (!frameless) {
            DeColor hdr_c = is_focus ? theme->win_header : theme->win_header_inactive;
            de_gfx_fill_round_rect(w->x, w->y, w->w, th, rad, hdr_c);
            de_gfx_fill_rect(w->x, w->y + th - rad, w->w, rad, hdr_c);
            de_gfx_fill_rect(w->x, w->y + th - 1, w->w, 1, theme->panel_border);

            int32_t cy = w->y + th / 2;
            const char* w_ico = (w->app_id == 0) ? "about" : (w->app_id == 1) ? "mon" : (w->app_id == 2) ? "term" : "default";
            de_gfx_draw_icon_bin(w_ico, w->x + 10, w->y + 5, 20, theme->accent);

            DeColor icon_col = is_focus ? theme->text_primary : theme->text_secondary;
            de_gfx_stroke_rect(w->x + w->w - 63, cy - 5, 10, 10, 1, icon_col);
            de_gfx_fill_rect(w->x + w->w - 63, cy - 5, 10, 2, icon_col);
            de_gfx_fill_rect(w->x + w->w - 43, cy + 3, 10, 2, icon_col);
            if (is_focus) {
                de_gfx_fill_circle(w->x + w->w - 18, cy, 8, DE_RGBA(218, 68, 83, 210));
            }
            for (int d = -4; d <= 4; d++) {
                de_gfx_fill_rect(w->x + w->w - 18 + d, cy + d, 2, 2, theme->text_primary);
                de_gfx_fill_rect(w->x + w->w - 18 + d, cy - d, 2, 2, theme->text_primary);
            }

            uint32_t tw = de_gfx_measure_text(w->title);
            int32_t tx = w->x + (w->w - (int32_t)tw) / 2;
            if (tx < w->x + 14) tx = w->x + 14;
            de_gfx_draw_text(w->title, tx, w->y + 21,
                             is_focus ? theme->text_primary : theme->text_secondary);
        }

        int32_t client_x = w->x;
        int32_t client_y = w->y + th;
        int32_t client_w = w->w;
        int32_t client_h = w->h - th;
        de_gfx_set_clip((DeRect){ client_x, client_y, client_w, client_h });

        if (w->sock_fd >= 0 && w->cached_surface_ptr && w->surface_w > 0 && w->surface_h > 0) {
            w->surface_dirty = false;
            de_gfx_blit_rgb32(client_x, client_y, (int32_t)w->surface_w, (int32_t)w->surface_h,
                              w->cached_surface_ptr, (int32_t)w->surface_w);
        } else if (w->shm_ipc && w->shm_ipc->magic == DE_IPC_MAGIC) {
            w->last_frame_seq = w->shm_ipc->frame_seq;
            if (w->shm_ipc->surface_shm_id >= 0 && w->shm_ipc->surface_w > 0 && w->shm_ipc->surface_h > 0) {
                if (w->cached_surface_shm_id != w->shm_ipc->surface_shm_id || !w->cached_surface_ptr) {
                    w->cached_surface_ptr = (const uint32_t*)sys_shm_map(w->shm_ipc->surface_shm_id);
                    w->cached_surface_shm_id = w->shm_ipc->surface_shm_id;
                }
                if (w->cached_surface_ptr) {
                    de_gfx_blit_rgb32(client_x, client_y, (int32_t)w->shm_ipc->surface_w, (int32_t)w->shm_ipc->surface_h, w->cached_surface_ptr, (int32_t)w->shm_ipc->surface_w);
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

bool de_wm_flush_dirty_shm(DeWindowManager* wm, const DeTheme* theme) {
    if (!wm || wm->count == 0) return false;
    DeWindow* top = wm->z_order[wm->count - 1];
    if (!top || !top->in_use || !top->visible || top->minimized) return false;
    if (top->sock_fd >= 0) {
        if (!top->surface_dirty || !top->cached_surface_ptr || top->surface_w == 0 || top->surface_h == 0)
            return false;
        for (uint32_t i = 0; i + 1 < wm->count; i++) {
            DeWindow* w = wm->z_order[i];
            if (w && w->in_use && ((w->sock_fd >= 0 && w->surface_dirty) ||
                (w->shm_ipc && w->shm_ipc->frame_seq != w->last_frame_seq))) {
                return false;
            }
        }
        top->surface_dirty = false;
        int32_t th = (top->flags & DE_WIN_FLAG_FRAMELESS) ? 0 : theme->title_h;
        int32_t cx = top->x;
        int32_t cy = top->y + th;
        int32_t cw = top->w;
        int32_t ch = top->h - th;
        if (cw <= 0 || ch <= 0) return true;
        int32_t dx = top->dmg_x, dy = top->dmg_y, dw = top->dmg_w, dh = top->dmg_h;
        if (dw <= 0 || dh <= 0) { dx = 0; dy = 0; dw = cw; dh = ch; }
        if (dx < 0) { dw += dx; dx = 0; }
        if (dy < 0) { dh += dy; dy = 0; }
        if (dx + dw > cw) dw = cw - dx;
        if (dy + dh > ch) dh = ch - dy;
        if (dw <= 0 || dh <= 0) return true;
        de_gfx_set_clip((DeRect){ cx + dx, cy + dy, dw, dh });
        de_gfx_blit_rgb32(cx, cy, (int32_t)top->surface_w, (int32_t)top->surface_h,
                          top->cached_surface_ptr, (int32_t)top->surface_w);
        de_gfx_reset_clip();
        de_gfx_swap_rect(cx + dx, cy + dy, dw, dh);
        return true;
    }
    if (!top->shm_ipc) return false;
    if (top->shm_ipc->magic != DE_IPC_MAGIC) return false;
    if (top->shm_ipc->frame_seq == top->last_frame_seq) return false;
    if (top->shm_ipc->surface_shm_id < 0 || top->shm_ipc->surface_w == 0 || top->shm_ipc->surface_h == 0) return false;

    for (uint32_t i = 0; i + 1 < wm->count; i++) {
        DeWindow* w = wm->z_order[i];
        if (w && w->in_use && w->shm_ipc && w->shm_ipc->frame_seq != w->last_frame_seq) {
            return false;
        }
    }

    top->last_frame_seq = top->shm_ipc->frame_seq;
    if (top->cached_surface_shm_id != top->shm_ipc->surface_shm_id || !top->cached_surface_ptr) {
        top->cached_surface_ptr = (const uint32_t*)sys_shm_map(top->shm_ipc->surface_shm_id);
        top->cached_surface_shm_id = top->shm_ipc->surface_shm_id;
    }
    if (!top->cached_surface_ptr) return false;

    int32_t th = (top->flags & DE_WIN_FLAG_FRAMELESS) ? 0 : theme->title_h;
    int32_t cx = top->x;
    int32_t cy = top->y + th;
    int32_t cw = top->w;
    int32_t ch = top->h - th;
    if (cw <= 0 || ch <= 0) return true;

    int32_t dx = top->shm_ipc->damage_x;
    int32_t dy = top->shm_ipc->damage_y;
    int32_t dw = (int32_t)top->shm_ipc->damage_w;
    int32_t dh = (int32_t)top->shm_ipc->damage_h;
    if (dw <= 0 || dh <= 0) { dx = 0; dy = 0; dw = cw; dh = ch; }
    if (dx < 0) { dw += dx; dx = 0; }
    if (dy < 0) { dh += dy; dy = 0; }
    if (dx + dw > cw) dw = cw - dx;
    if (dy + dh > ch) dh = ch - dy;
    if (dw <= 0 || dh <= 0) return true;

    de_gfx_set_clip((DeRect){ cx + dx, cy + dy, dw, dh });
    de_gfx_blit_rgb32(cx, cy, (int32_t)top->shm_ipc->surface_w, (int32_t)top->shm_ipc->surface_h,
                      top->cached_surface_ptr, (int32_t)top->shm_ipc->surface_w);
    de_gfx_reset_clip();
    de_gfx_swap_rect(cx + dx, cy + dy, dw, dh);
    return true;
}

bool de_wm_poll_sockets(DeWindowManager* wm, const DeTheme* theme, int* out_req_theme) {
    if (!wm || wm->listen_fd < 0) return false;
    bool changed = false;

    for (;;) {
        int cfd = px_accept4(wm->listen_fd, 0, 0, PX_SOCK_NONBLOCK);
        if (cfd < 0) break;
        bool placed = false;
        for (int i = 0; i < DE_MAX_WINDOWS; i++) {
            if (wm->client_fds[i] < 0) {
                wm->client_fds[i] = cfd;
                placed = true;
                break;
            }
        }
        if (!placed) px_close(cfd);
    }

    for (int ci = 0; ci < DE_MAX_WINDOWS; ci++) {
        int fd = wm->client_fds[ci];
        if (fd < 0) continue;

        for (;;) {
            PxProtoMsg msg;
            PxIoVec iov;
            iov.iov_base = (uint64_t)&msg;
            iov.iov_len = sizeof(msg);
            uint8_t cbuf[64];
            for (uint32_t k = 0; k < sizeof(cbuf); k++) cbuf[k] = 0;
            PxMsgHdr hdr;
            hdr.msg_name = 0;
            hdr.msg_namelen = 0;
            hdr.__pad1 = 0;
            hdr.msg_iov = (uint64_t)&iov;
            hdr.msg_iovlen = 1;
            hdr.msg_control = (uint64_t)cbuf;
            hdr.msg_controllen = sizeof(cbuf);
            hdr.msg_flags = 0;
            hdr.__pad2 = 0;

            int64_t r = px_recvmsg(fd, &hdr, PX_MSG_DONTWAIT);
            if (r == -11) break; /* EAGAIN: нет данных */
            if (r <= 0) {
                for (int wi = 0; wi < DE_MAX_WINDOWS; wi++) {
                    DeWindow* w = &wm->pool[wi];
                    if (w->in_use && w->sock_fd == fd) {
                        w->sock_fd = -1;
                        de_wm_close_window(wm, w);
                        changed = true;
                    }
                }
                px_close(fd);
                wm->client_fds[ci] = -1;
                break;
            }
            if ((uint64_t)r < sizeof(msg) || msg.magic != PX_PROTO_MAGIC) continue;
            msg.text[sizeof(msg.text) - 1] = '\0';

            int recv_fd = -1;
            if (hdr.msg_controllen >= sizeof(PxCMsgHdr) + 4) {
                PxCMsgHdr* ch = (PxCMsgHdr*)cbuf;
                if (ch->cmsg_level == PX_SOL_SOCKET && ch->cmsg_type == PX_SCM_RIGHTS) {
                    recv_fd = *(int32_t*)(cbuf + sizeof(PxCMsgHdr));
                }
            }

            if (msg.type == PX_C2S_CREATE_WINDOW) {
                uint32_t rflags = (uint32_t)msg.flags;
                int32_t min_w = (rflags & DE_WIN_FLAG_FRAMELESS) ? 32 : 120;
                int32_t min_h = (rflags & DE_WIN_FLAG_FRAMELESS) ? 24 : 80;
                int32_t rw = msg.w >= min_w ? msg.w : 640;
                int32_t rh = msg.h >= min_h ? msg.h : 420;
                if (rw > SCREEN_W - 40) rw = SCREEN_W - 40;
                if (rh > SCREEN_H - theme->bar_h - theme->dock_h - 40)
                    rh = SCREEN_H - theme->bar_h - theme->dock_h - 40;
                int32_t rx = (msg.x >= 0) ? msg.x : (160 + (int32_t)(wm->count * 32));
                int32_t ry = (msg.y >= 0) ? msg.y : (theme->bar_h + 36 + (int32_t)(wm->count * 24));
                int32_t th = (rflags & DE_WIN_FLAG_FRAMELESS) ? 0 : theme->title_h;
                const char* title = msg.text[0] ? msg.text : "Qt 6 Application";

                DeWindow* win = de_wm_create_window(wm, theme, title, rx, ry, rw, rh + th, 100 + (int)wm->count);
                wm_dbg_str("[de_wm] CREATE rx="); wm_dbg_int(rx);
                wm_dbg_str(" ry="); wm_dbg_int(ry);
                wm_dbg_str(" th="); wm_dbg_int(th);
                wm_dbg_str(" fl="); wm_dbg_int((int32_t)rflags);
                wm_dbg_str("\n");
                if (win) {
                    win->flags = rflags;
                    win->sock_fd = fd;
                    win->client_win_id = msg.win_id;
                    win->last_sent_x = rx;
                    win->last_sent_y = ry + th;
                    win->last_sent_w = rw;
                    win->last_sent_h = rh;

                    PxProtoMsg resp;
                    for (uint32_t k = 0; k < sizeof(resp); k++) ((uint8_t*)&resp)[k] = 0;
                    resp.magic = PX_PROTO_MAGIC;
                    resp.type = PX_S2C_CREATED;
                    resp.win_id = msg.win_id;
                    resp.x = rx;
                    resp.y = ry + th;
                    resp.w = rw;
                    resp.h = rh;
                    resp.param = (int32_t)theme->id;
                    wm_sock_send(fd, &resp);
                    changed = true;
                }
            } else if (msg.type == PX_C2S_ATTACH_BUFFER) {
                DeWindow* w = wm_find_by_sock(wm, fd, msg.win_id);
                bool valid_dims = (w && recv_fd >= 0 && msg.w > 0 && msg.h > 0 &&
                                   msg.w <= SCREEN_W && msg.h <= SCREEN_H);
                uint64_t map_len = valid_dims ? ((uint64_t)msg.w * (uint64_t)msg.h * 4ULL) : 0;
                PxStat st;
                bool valid_fd = valid_dims && map_len > 0 && map_len <= (16ULL * 1024ULL * 1024ULL) &&
                                (px_fstat(recv_fd, &st) == 0) && (st.st_size >= (int64_t)map_len);
                if (valid_fd) {
                    void* ptr = px_mmap(0, map_len, PX_PROT_READ | PX_PROT_WRITE, PX_MAP_SHARED, recv_fd, 0);
                    if (ptr) {
                        if (w->surface_memfd >= 0) {
                            if (w->cached_surface_ptr && w->surface_map_len > 0) {
                                px_munmap((void*)w->cached_surface_ptr, w->surface_map_len);
                            }
                            px_close(w->surface_memfd);
                        }
                        w->surface_memfd = recv_fd;
                        w->surface_w = (uint32_t)msg.w;
                        w->surface_h = (uint32_t)msg.h;
                        w->surface_map_len = map_len;
                        w->cached_surface_ptr = (const uint32_t*)ptr;
                        w->surface_dirty = true;
                        w->dmg_x = 0; w->dmg_y = 0; w->dmg_w = msg.w; w->dmg_h = msg.h;
                    } else {
                        px_close(recv_fd);
                    }
                } else if (recv_fd >= 0) {
                    px_close(recv_fd);
                }
            } else if (msg.type == PX_C2S_COMMIT) {
                DeWindow* w = wm_find_by_sock(wm, fd, msg.win_id);
                if (w) {
                    w->surface_dirty = true;
                    w->dmg_x = msg.x < 0 ? 0 : msg.x;
                    w->dmg_y = msg.y < 0 ? 0 : msg.y;
                    w->dmg_w = (msg.w > SCREEN_W) ? SCREEN_W : msg.w;
                    w->dmg_h = (msg.h > SCREEN_H) ? SCREEN_H : msg.h;
                    if (wm->count > 0 && w != wm->z_order[wm->count - 1]) changed = true;
                }
            } else if (msg.type == PX_C2S_SET_GEOMETRY) {
                DeWindow* w = wm_find_by_sock(wm, fd, msg.win_id);
                if (w) {
                    int32_t th = (w->flags & DE_WIN_FLAG_FRAMELESS) ? 0 : theme->title_h;
                    if ((w->flags & DE_WIN_FLAG_FRAMELESS) && (msg.x > 0 || msg.y > 0)) {
                        w->x = msg.x;
                        w->y = msg.y;
                    }
                    if (msg.w >= 64) w->w = (msg.w > SCREEN_W) ? SCREEN_W : msg.w;
                    if (msg.h >= 32) {
                        int32_t gh = (msg.h > SCREEN_H - th) ? (SCREEN_H - th) : msg.h;
                        w->h = gh + th;
                    }
                    w->last_sent_x = w->x;
                    w->last_sent_y = w->y + th;
                    w->last_sent_w = w->w;
                    w->last_sent_h = w->h - th;
                    changed = true;
                }
            } else if (msg.type == PX_C2S_DESTROY_WINDOW) {
                DeWindow* w = wm_find_by_sock(wm, fd, msg.win_id);
                if (w) {
                    w->sock_fd = -1;
                    de_wm_close_window(wm, w);
                    changed = true;
                }
            } else if (msg.type == PX_C2S_SET_THEME) {
                if (msg.param < 0 || msg.param > 2) continue;
                if (out_req_theme) *out_req_theme = msg.param;
                PxProtoMsg tm;
                for (uint32_t k = 0; k < sizeof(tm); k++) ((uint8_t*)&tm)[k] = 0;
                tm.magic = PX_PROTO_MAGIC;
                tm.type = PX_S2C_THEME;
                tm.param = msg.param;
                for (int k = 0; k < DE_MAX_WINDOWS; k++) {
                    if (wm->client_fds[k] >= 0) wm_sock_send(wm->client_fds[k], &tm);
                }
                changed = true;
            } else if (msg.type == PX_C2S_SET_CLIPBOARD) {
                de_strcpy(wm->clip_text, msg.text, sizeof(wm->clip_text));
                PxProtoMsg cm;
                for (uint32_t k = 0; k < sizeof(cm); k++) ((uint8_t*)&cm)[k] = 0;
                cm.magic = PX_PROTO_MAGIC;
                cm.type = PX_S2C_CLIPBOARD;
                de_strcpy(cm.text, wm->clip_text, sizeof(cm.text));
                for (int k = 0; k < DE_MAX_WINDOWS; k++) {
                    if (wm->client_fds[k] >= 0 && wm->client_fds[k] != fd) {
                        wm_sock_send(wm->client_fds[k], &cm);
                    }
                }
            }
        }
    }
    return changed;
}
