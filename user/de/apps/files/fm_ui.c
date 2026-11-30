#include "fm_ui.h"
#include "fm_vfs.h"
#include "app_gfx.h"

/* Палитра Breeze Dark */
#define C_BG_WINDOW     app_rgb(35, 38, 41)
#define C_BG_VIEW       app_rgb(27, 30, 32)
#define C_BG_SIDEBAR    app_rgb(30, 33, 36)
#define C_BG_TOOLBAR    app_rgb(42, 46, 50)
#define C_BG_BTN        app_rgb(53, 58, 64)
#define C_BG_BTN_ACT    app_rgb(46, 86, 118)
#define C_BG_ROW_ALT    app_rgb(31, 34, 37)
#define C_BG_SELECTED   app_rgb(41, 128, 185)
#define C_BORDER        app_rgb(66, 72, 79)
#define C_BREEZE_CYAN   app_rgb(61, 174, 233)
#define C_FOLDER_BLUE   app_rgb(61, 174, 233)
#define C_FOLDER_DARK   app_rgb(41, 128, 185)
#define C_APP_GREEN     app_rgb(46, 204, 113)
#define C_CFG_ORANGE    app_rgb(243, 156, 18)
#define C_TXT_GRAY      app_rgb(189, 195, 199)
#define C_DANGER_RED    app_rgb(218, 68, 83)

typedef struct {
    int32_t x, w;
    const char* label;
    int id;
} TbBtn;

static const TbBtn tb_buttons[] = {
    {   8, 28, "<",       1 },
    {  40, 28, ">",       2 },
    {  72, 28, "^",       3 },
    { 104, 44, "Home",    4 },
    { 156, 48, "Split",   5 },
    { 210, 48, "Icons",   6 },
    { 262, 46, "List",    7 },
    { 312, 54, "Detail",  8 },
    { 374, 44, "Sort",    9 },
    { 422, 42, "Info",   10 },
    { 472, 44, "+Dir",   11 },
    { 520, 48, "+File",  12 },
    { 572, 38, "Del",    13 },
    { 614, 34, "Ref",    14 },
};
#define TB_BTN_COUNT (int)(sizeof(tb_buttons) / sizeof(tb_buttons[0]))

typedef struct {
    const char* label;
    const char* path;
} PlaceItem;

static const PlaceItem places_list[] = {
    { "Root (/)",    "/" },
    { "Apps",        "/apps" },
    { "GUI Apps",    "/apps/GUI" },
    { "System",      "/system" },
    { "Drivers",     "/drivers" },
    { "Config",      "/config" },
    { "User",        "/user" },
};
#define PLACES_COUNT (int)(sizeof(places_list) / sizeof(places_list[0]))

static void draw_border_box(DeWindowIpc* ipc, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t bg, uint32_t border) {
    app_fill_rect(ipc, x, y, w, h, border);
    if (w > 2 && h > 2) app_fill_rect(ipc, x + 1, y + 1, w - 2, h - 2, bg);
}

static void draw_folder_icon(DeWindowIpc* ipc, int32_t x, int32_t y, int32_t sz) {
    int32_t tab_w = sz / 2;
    int32_t tab_h = sz / 5 + 2;
    app_fill_rect(ipc, x, y + 1, tab_w, tab_h, C_FOLDER_DARK);
    app_fill_rect(ipc, x, y + tab_h, sz, sz - tab_h, C_FOLDER_BLUE);
    app_fill_rect(ipc, x + 2, y + tab_h + 2, sz - 4, 2, app_rgb(130, 210, 248));
}

static void draw_file_icon(DeWindowIpc* ipc, int32_t x, int32_t y, int32_t sz, const FmItem* it) {
    uint32_t badge = C_TXT_GRAY;
    if (de_ends_with(it->name, ".plx") || de_ends_with(it->name, ".elf")) badge = C_APP_GREEN;
    else if (de_ends_with(it->name, ".cfg") || de_ends_with(it->name, ".conf") || de_ends_with(it->name, ".lnk"))
        badge = C_CFG_ORANGE;
    else if (de_ends_with(it->name, ".sh"))
        badge = C_BREEZE_CYAN;

    int32_t w = (sz * 4) / 5;
    int32_t ox = x + (sz - w) / 2;
    app_fill_rect(ipc, ox, y, w, sz, app_rgb(220, 224, 230));
    app_fill_rect(ipc, ox + w - 5, y, 5, 5, app_rgb(155, 162, 170));
    app_fill_rect(ipc, ox + 2, y + sz - 7, w - 4, 5, badge);
}

static void draw_toolbar(DeWindowIpc* ipc, const FmState* st, int32_t w) {
    app_fill_rect(ipc, 0, 0, w, FM_TOOLBAR_H, C_BG_TOOLBAR);
    app_fill_rect(ipc, 0, FM_TOOLBAR_H - 1, w, 1, C_BORDER);

    for (int i = 0; i < TB_BTN_COUNT; i++) {
        const TbBtn* b = &tb_buttons[i];
        if (b->x + b->w > w - 120) break;
        bool active = false;
        if (b->id == 5 && st->split_mode) active = true;
        if (b->id == 6 && st->view_mode == VIEW_ICONS) active = true;
        if (b->id == 7 && st->view_mode == VIEW_LIST) active = true;
        if (b->id == 8 && st->view_mode == VIEW_DETAILS) active = true;
        if (b->id == 10 && st->show_info) active = true;

        uint32_t bg = active ? C_BG_BTN_ACT : C_BG_BTN;
        if (b->id == 13) bg = app_rgb(88, 42, 48);
        draw_border_box(ipc, b->x, 6, b->w, 26, bg, active ? C_BREEZE_CYAN : C_BORDER);
        app_draw_text(ipc, b->label, b->x + 6, 23, 236, 240, 244);
    }

    int32_t fx = w - 160;
    if (fx > 654) {
        draw_border_box(ipc, fx, 6, 152, 26, C_BG_VIEW, st->filter_active ? C_BREEZE_CYAN : C_BORDER);
        if (st->filter[0]) {
            app_draw_text(ipc, st->filter, fx + 8, 23, 240, 244, 248);
        } else {
            app_draw_text(ipc, "Filter...", fx + 8, 23, 130, 138, 148);
        }
    }
}

static void draw_tabs(DeWindowIpc* ipc, const FmState* st, int32_t w) {
    int32_t y0 = FM_TOOLBAR_H;
    app_fill_rect(ipc, 0, y0, w, FM_TABS_H, app_rgb(30, 33, 36));
    app_fill_rect(ipc, 0, y0 + FM_TABS_H - 1, w, 1, C_BORDER);

    int32_t tx = 4;
    for (int i = 0; i < st->tab_count; i++) {
        int32_t tw = 118;
        if (tx + tw > w - 34) break;
        bool act = (i == st->active_tab);
        app_fill_rect(ipc, tx, y0 + 2, tw, FM_TABS_H - 3, act ? C_BG_WINDOW : app_rgb(38, 42, 46));
        if (act) app_fill_rect(ipc, tx, y0 + 2, tw, 2, C_BREEZE_CYAN);
        app_draw_text(ipc, st->tabs[i].title, tx + 8, y0 + 19, act ? 245 : 170, act ? 248 : 178, act ? 250 : 186);
        if (st->tab_count > 1) {
            app_draw_text(ipc, "x", tx + tw - 14, y0 + 19, 175, 180, 188);
        }
        tx += tw + 3;
    }
    if (st->tab_count < FM_MAX_TABS && tx + 24 < w) {
        draw_border_box(ipc, tx, y0 + 3, 22, 20, C_BG_BTN, C_BORDER);
        app_draw_text(ipc, "+", tx + 7, y0 + 18, 230, 235, 240);
    }
}

static void draw_breadcrumbs(DeWindowIpc* ipc, const FmState* st, int32_t w) {
    int32_t y0 = FM_TOOLBAR_H + FM_TABS_H;
    int32_t x0 = FM_SIDEBAR_W + 6;
    int32_t bw = w - x0 - (st->show_info ? FM_INFO_W + 6 : 6);
    const FmPane* p = (st->split_mode && st->active_pane == 1) ? &st->right_pane : &st->tabs[st->active_tab].pane;

    app_fill_rect(ipc, FM_SIDEBAR_W, y0, w - FM_SIDEBAR_W, FM_CRUMB_H, C_BG_WINDOW);
    draw_border_box(ipc, x0, y0 + 3, bw, FM_CRUMB_H - 6, C_BG_VIEW, C_BORDER);

    int32_t cx = x0 + 8;
    app_draw_text(ipc, "/", cx, y0 + 19, 61, 174, 233);
    cx += 16;

    const char* s = p->cwd;
    if (s[0] == '/') s++;
    while (*s && cx < x0 + bw - 32) {
        char seg[32];
        int n = 0;
        while (*s && *s != '/' && n < 31) seg[n++] = *s++;
        seg[n] = '\0';
        if (*s == '/') s++;
        app_draw_text(ipc, ">", cx, y0 + 19, 130, 138, 148);
        cx += 14;
        app_draw_text(ipc, seg, cx, y0 + 19, 232, 236, 240);
        cx += app_measure_text(seg) + 8;
    }
}

static void draw_sidebar(DeWindowIpc* ipc, const FmState* st, int32_t h) {
    int32_t y0 = FM_TOOLBAR_H + FM_TABS_H;
    int32_t sh = h - y0 - FM_STATUS_H;
    const FmPane* p = (st->split_mode && st->active_pane == 1) ? &st->right_pane : &st->tabs[st->active_tab].pane;

    app_fill_rect(ipc, 0, y0, FM_SIDEBAR_W, sh, C_BG_SIDEBAR);
    app_fill_rect(ipc, FM_SIDEBAR_W - 1, y0, 1, sh, C_BORDER);
    app_draw_text(ipc, "PLACES", 12, y0 + 20, 140, 150, 162);

    for (int i = 0; i < PLACES_COUNT; i++) {
        int32_t ry = y0 + 28 + i * 28;
        if (ry + 24 > h - FM_STATUS_H) break;
        bool act = (de_strcmp(p->cwd, places_list[i].path) == 0);
        if (act) app_fill_rect(ipc, 6, ry, FM_SIDEBAR_W - 12, 24, C_BG_BTN_ACT);
        app_fill_rect(ipc, 14, ry + 6, 10, 10, act ? C_BREEZE_CYAN : C_FOLDER_DARK);
        app_draw_text(ipc, places_list[i].label, 32, ry + 17, act ? 245 : 210, act ? 248 : 215, act ? 252 : 220);
    }

    int32_t dev_y = y0 + 36 + PLACES_COUNT * 28;
    if (dev_y + 44 < h - FM_STATUS_H) {
        app_draw_text(ipc, "DEVICES", 12, dev_y + 14, 140, 150, 162);
        app_fill_rect(ipc, 14, dev_y + 26, 10, 10, C_APP_GREEN);
        app_draw_text(ipc, "Ext4 Root", 32, dev_y + 36, 210, 215, 220);
    }
}

static void draw_pane(DeWindowIpc* ipc, const FmState* st, const FmPane* p,
                      int32_t px, int32_t py, int32_t pw, int32_t ph, bool focused) {
    draw_border_box(ipc, px, py, pw, ph, C_BG_VIEW, focused ? C_BREEZE_CYAN : C_BORDER);

    if (st->view_mode == VIEW_ICONS) {
        int32_t cell_w = 96;
        int32_t cell_h = 74;
        int cols = (pw - 16) / cell_w;
        if (cols < 1) cols = 1;
        int max_rows = (ph - 12) / cell_h;
        int max_vis = cols * (max_rows + 1);
        int start = p->scroll * cols;

        for (int idx = 0; idx < max_vis && (start + idx) < p->filtered_count; idx++) {
            int fi = start + idx;
            const FmItem* it = &p->items[p->filtered[fi]];
            int col = idx % cols;
            int row = idx / cols;
            int32_t ix = px + 8 + col * cell_w;
            int32_t iy = py + 8 + row * cell_h;
            if (iy + cell_h > py + ph) break;

            if (fi == p->selected) {
                app_fill_rect(ipc, ix, iy, cell_w - 6, cell_h - 4, C_BG_SELECTED);
            }
            if (it->file_type == 2) draw_folder_icon(ipc, ix + 26, iy + 6, 32);
            else                    draw_file_icon(ipc, ix + 26, iy + 6, 32, it);

            char short_name[14];
            de_strcpy(short_name, it->name, 14);
            app_draw_text(ipc, short_name, ix + 6, iy + 58, 236, 240, 244);
        }
    } else {
        int32_t row_h = 24;
        int32_t start_y = py + 4;
        if (st->view_mode == VIEW_DETAILS) {
            app_fill_rect(ipc, px + 1, py + 1, pw - 2, 22, C_BG_TOOLBAR);
            app_draw_text(ipc, "Name", px + 28, py + 16, 175, 182, 190);
            if (pw > 260) app_draw_text(ipc, "Size", px + pw - 150, py + 16, 175, 182, 190);
            if (pw > 180) app_draw_text(ipc, "Type", px + pw - 78, py + 16, 175, 182, 190);
            start_y = py + 24;
        }

        int max_rows = (py + ph - start_y - 2) / row_h;
        for (int r = 0; r < max_rows && (p->scroll + r) < p->filtered_count; r++) {
            int fi = p->scroll + r;
            const FmItem* it = &p->items[p->filtered[fi]];
            int32_t ry = start_y + r * row_h;
            uint32_t rbg = (fi == p->selected) ? C_BG_SELECTED : ((r & 1) ? C_BG_ROW_ALT : C_BG_VIEW);
            app_fill_rect(ipc, px + 2, ry, pw - 4, row_h - 1, rbg);

            if (it->file_type == 2) draw_folder_icon(ipc, px + 8, ry + 4, 15);
            else                    draw_file_icon(ipc, px + 8, ry + 4, 15, it);

            app_draw_text(ipc, it->name, px + 30, ry + 17, 236, 240, 244);
            if (st->view_mode == VIEW_DETAILS) {
                if (pw > 260 && it->file_type != 2) {
                    char sz[24];
                    fm_format_size(it->size, sz, sizeof(sz));
                    app_draw_text(ipc, sz, px + pw - 150, ry + 17, 180, 188, 196);
                }
                if (pw > 180) {
                    app_draw_text(ipc, fm_file_type_label(it), px + pw - 78, ry + 17, 160, 170, 180);
                }
            }
        }
    }
}

static void draw_info_panel(DeWindowIpc* ipc, const FmState* st, int32_t w, int32_t h) {
    if (!st->show_info) return;
    int32_t y0 = FM_TOOLBAR_H + FM_TABS_H;
    int32_t ix = w - FM_INFO_W;
    int32_t ih = h - y0 - FM_STATUS_H;

    app_fill_rect(ipc, ix, y0, FM_INFO_W, ih, C_BG_SIDEBAR);
    app_fill_rect(ipc, ix, y0, 1, ih, C_BORDER);
    app_draw_text(ipc, "INFORMATION", ix + 14, y0 + 20, 140, 150, 162);

    const FmPane* p = (st->split_mode && st->active_pane == 1) ? &st->right_pane : &st->tabs[st->active_tab].pane;
    if (p->selected < 0 || p->selected >= p->filtered_count) {
        app_draw_text(ipc, "No selection", ix + 14, y0 + 50, 150, 158, 168);
        app_draw_text(ipc, p->cwd, ix + 14, y0 + 76, 185, 192, 200);
        return;
    }

    const FmItem* it = &p->items[p->filtered[p->selected]];
    if (it->file_type == 2) draw_folder_icon(ipc, ix + 72, y0 + 36, 48);
    else                    draw_file_icon(ipc, ix + 72, y0 + 36, 48, it);

    app_draw_text(ipc, it->name, ix + 14, y0 + 110, 240, 244, 248);
    app_draw_text(ipc, fm_file_type_label(it), ix + 14, y0 + 132, 61, 174, 233);
    if (it->file_type != 2) {
        char sz[24];
        fm_format_size(it->size, sz, sizeof(sz));
        app_draw_text(ipc, sz, ix + 14, y0 + 154, 190, 198, 206);
    }
}

static void draw_statusbar(DeWindowIpc* ipc, const FmState* st, int32_t w, int32_t h) {
    int32_t y0 = h - FM_STATUS_H;
    app_fill_rect(ipc, 0, y0, w, FM_STATUS_H, C_BG_TOOLBAR);
    app_fill_rect(ipc, 0, y0, w, 1, C_BORDER);

    const FmPane* p = (st->split_mode && st->active_pane == 1) ? &st->right_pane : &st->tabs[st->active_tab].pane;
    int dirs = 0, files = 0;
    for (int i = 0; i < p->filtered_count; i++) {
        if (p->items[p->filtered[i]].file_type == 2) dirs++;
        else files++;
    }

    char summary[64];
    summary[0] = '\0';
    char tmp[16];
    /* Простое встроенное форматирование */
    int k = 0;
    int vals[2] = { dirs, files };
    const char* lbls[2] = { " folders, ", " files" };
    for (int v = 0; v < 2; v++) {
        int x = vals[v], n = 0;
        if (x == 0) tmp[n++] = '0';
        while (x > 0 && n < 15) { tmp[n++] = (char)('0' + (x % 10)); x /= 10; }
        while (n > 0 && k < 60) summary[k++] = tmp[--n];
        for (int j = 0; lbls[v][j] && k < 60; j++) summary[k++] = lbls[v][j];
    }
    summary[k] = '\0';

    app_draw_text(ipc, summary, 12, y0 + 17, 200, 206, 214);
    if (st->clip_op != CLIP_NONE) {
        app_draw_text(ipc, st->clip_op == CLIP_CUT ? "[Cut ready]" : "[Copied]", 210, y0 + 17, 61, 174, 233);
    }
    if (st->status_msg[0] && w > 420) {
        app_draw_text(ipc, st->status_msg, w - 210, y0 + 17, 165, 174, 184);
    }
}

static void draw_context_menu(DeWindowIpc* ipc, const FmState* st) {
    if (!st->ctx_open) return;
    static const char* labels[8] = {
        "Open", "Copy", "Cut", "Paste", "Rename", "Duplicate", "Properties", "Delete"
    };
    int32_t mw = 136;
    int32_t mh = 8 * 24 + 8;
    draw_border_box(ipc, st->ctx_x, st->ctx_y, mw, mh, C_BG_TOOLBAR, C_BREEZE_CYAN);
    for (int i = 0; i < 8; i++) {
        int32_t iy = st->ctx_y + 4 + i * 24;
        uint32_t fg = (i == 7) ? C_DANGER_RED : app_rgb(236, 240, 244);
        if (i == 3 && st->clip_op == CLIP_NONE) fg = app_rgb(120, 126, 134);
        app_draw_text(ipc, labels[i], st->ctx_x + 12, iy + 17,
                      (fg >> 16) & 0xFF, (fg >> 8) & 0xFF, fg & 0xFF);
    }
}

static void draw_modal(DeWindowIpc* ipc, const FmState* st, int32_t w, int32_t h) {
    if (st->modal == MODAL_NONE) return;
    int32_t mw = (st->modal == MODAL_PREVIEW) ? 460 : 340;
    int32_t mh = (st->modal == MODAL_PREVIEW) ? 280 : (st->modal == MODAL_PROPS ? 190 : 136);
    if (mw > w - 20) mw = w - 20;
    if (mh > h - 20) mh = h - 20;
    int32_t mx = (w - mw) / 2;
    int32_t my = (h - mh) / 2;

    draw_border_box(ipc, mx, my, mw, mh, C_BG_TOOLBAR, C_BREEZE_CYAN);
    app_fill_rect(ipc, mx + 1, my + 1, mw - 2, 28, C_BG_WINDOW);

    if (st->modal == MODAL_MKDIR || st->modal == MODAL_MKFILE || st->modal == MODAL_RENAME) {
        const char* title = (st->modal == MODAL_MKDIR) ? "New Folder" :
                            (st->modal == MODAL_MKFILE) ? "New File" : "Rename";
        app_draw_text(ipc, title, mx + 12, my + 20, 240, 244, 248);
        draw_border_box(ipc, mx + 14, my + 44, mw - 28, 28, C_BG_VIEW, C_BREEZE_CYAN);
        app_draw_text(ipc, st->modal_input, mx + 22, my + 63, 245, 248, 250);
        draw_border_box(ipc, mx + mw - 156, my + mh - 38, 66, 26, C_BG_SELECTED, C_BREEZE_CYAN);
        app_draw_text(ipc, "OK", mx + mw - 134, my + mh - 20, 250, 252, 255);
        draw_border_box(ipc, mx + mw - 82, my + mh - 38, 68, 26, C_BG_BTN, C_BORDER);
        app_draw_text(ipc, "Cancel", mx + mw - 72, my + mh - 20, 220, 225, 230);
    } else if (st->modal == MODAL_CONFIRM_DEL) {
        app_draw_text(ipc, "Confirm Delete", mx + 12, my + 20, 255, 130, 130);
        app_draw_text(ipc, fm_basename(st->modal_target), mx + 14, my + 58, 236, 240, 244);
        draw_border_box(ipc, mx + mw - 156, my + mh - 38, 66, 26, C_DANGER_RED, C_DANGER_RED);
        app_draw_text(ipc, "Delete", mx + mw - 146, my + mh - 20, 255, 255, 255);
        draw_border_box(ipc, mx + mw - 82, my + mh - 38, 68, 26, C_BG_BTN, C_BORDER);
        app_draw_text(ipc, "Cancel", mx + mw - 72, my + mh - 20, 220, 225, 230);
    } else if (st->modal == MODAL_PROPS) {
        app_draw_text(ipc, "Properties", mx + 12, my + 20, 240, 244, 248);
        app_draw_text(ipc, st->modal_target, mx + 14, my + 54, 61, 174, 233);
        char sz[32];
        fm_format_size(st->props_size, sz, sizeof(sz));
        app_draw_text(ipc, sz, mx + 14, my + 82, 220, 225, 230);
        draw_border_box(ipc, mx + mw - 82, my + mh - 38, 68, 26, C_BG_BTN, C_BORDER);
        app_draw_text(ipc, "Close", mx + mw - 68, my + mh - 20, 220, 225, 230);
    } else if (st->modal == MODAL_PREVIEW) {
        app_draw_text(ipc, fm_basename(st->modal_target), mx + 12, my + 20, 240, 244, 248);
        int line = 0, pos = 0;
        char lbuf[60];
        while (pos < st->preview_len && line < 9) {
            int k = 0;
            while (pos < st->preview_len && st->preview_buf[pos] != '\n' && k < 56) {
                char ch = st->preview_buf[pos++];
                lbuf[k++] = (ch >= 32 && ch < 127) ? ch : '.';
            }
            if (pos < st->preview_len && st->preview_buf[pos] == '\n') pos++;
            lbuf[k] = '\0';
            if (k > 0) app_draw_text(ipc, lbuf, mx + 14, my + 48 + line * 20, 218, 224, 230);
            line++;
        }
        draw_border_box(ipc, mx + mw - 82, my + mh - 36, 68, 24, C_BG_BTN, C_BORDER);
        app_draw_text(ipc, "Close", mx + mw - 68, my + mh - 19, 220, 225, 230);
    }
}

void fm_ui_render(DeWindowIpc* ipc, const FmState* st) {
    int32_t w = ipc->win_w;
    int32_t h = ipc->win_h;

    app_begin(ipc);
    app_fill_rect(ipc, 0, 0, w, h, C_BG_WINDOW);

    draw_toolbar(ipc, st, w);
    draw_tabs(ipc, st, w);
    draw_sidebar(ipc, st, h);
    draw_breadcrumbs(ipc, st, w);
    draw_info_panel(ipc, st, w, h);

    int32_t vx = FM_SIDEBAR_W + 6;
    int32_t vy = FM_TOOLBAR_H + FM_TABS_H + FM_CRUMB_H;
    int32_t vw = w - vx - (st->show_info ? FM_INFO_W + 6 : 6);
    int32_t vh = h - vy - FM_STATUS_H - 4;

    if (st->split_mode && vw > 240) {
        int32_t lw = (vw - 6) / 2;
        int32_t rw = vw - lw - 6;
        draw_pane(ipc, st, &st->tabs[st->active_tab].pane, vx, vy, lw, vh, st->active_pane == 0);
        draw_pane(ipc, st, &st->right_pane, vx + lw + 6, vy, rw, vh, st->active_pane == 1);
    } else {
        draw_pane(ipc, st, &st->tabs[st->active_tab].pane, vx, vy, vw, vh, true);
    }

    draw_statusbar(ipc, st, w, h);
    draw_context_menu(ipc, st);
    draw_modal(ipc, st, w, h);
    app_commit(ipc);
}

int fm_ui_toolbar_hit(int32_t mx, int32_t my, int32_t win_w) {
    if (my < 6 || my > 32) return 0;
    if (mx >= win_w - 160 && mx <= win_w - 8 && win_w - 160 > 654) return 100; /* поле фильтра */
    for (int i = 0; i < TB_BTN_COUNT; i++) {
        if (mx >= tb_buttons[i].x && mx <= tb_buttons[i].x + tb_buttons[i].w) {
            return tb_buttons[i].id;
        }
    }
    return 0;
}

int fm_ui_sidebar_hit(int32_t mx, int32_t my) {
    int32_t y0 = FM_TOOLBAR_H + FM_TABS_H;
    if (mx < 0 || mx >= FM_SIDEBAR_W || my < y0 + 28) return -1;
    int idx = (my - (y0 + 28)) / 28;
    return (idx >= 0 && idx < PLACES_COUNT) ? idx : -1;
}

int fm_ui_tab_hit(const FmState* st, int32_t mx, int32_t my, int32_t win_w, bool* out_close, bool* out_new) {
    int32_t y0 = FM_TOOLBAR_H;
    *out_close = false;
    *out_new = false;
    if (my < y0 || my >= y0 + FM_TABS_H) return -1;

    int32_t tx = 4;
    for (int i = 0; i < st->tab_count; i++) {
        int32_t tw = 118;
        if (tx + tw > win_w - 34) break;
        if (mx >= tx && mx < tx + tw) {
            if (st->tab_count > 1 && mx >= tx + tw - 18) *out_close = true;
            return i;
        }
        tx += tw + 3;
    }
    if (st->tab_count < FM_MAX_TABS && mx >= tx && mx <= tx + 22) {
        *out_new = true;
    }
    return -1;
}

int fm_ui_crumb_hit(const FmPane* p, int32_t mx, int32_t my, int32_t win_w, bool show_info, char* out_path, int max_len) {
    int32_t y0 = FM_TOOLBAR_H + FM_TABS_H;
    int32_t x0 = FM_SIDEBAR_W + 6;
    int32_t bw = win_w - x0 - (show_info ? FM_INFO_W + 6 : 6);
    if (my < y0 || my >= y0 + FM_CRUMB_H || mx < x0 || mx >= x0 + bw) return 0;

    int32_t cx = x0 + 8;
    if (mx < cx + 16) {
        de_strcpy(out_path, "/", max_len);
        return 1;
    }
    cx += 16;

    char accum[FM_PATH_MAX];
    de_strcpy(accum, "/", FM_PATH_MAX);
    const char* s = p->cwd;
    if (s[0] == '/') s++;
    while (*s) {
        char seg[32];
        int n = 0;
        while (*s && *s != '/' && n < 31) seg[n++] = *s++;
        seg[n] = '\0';
        if (*s == '/') s++;
        if (de_strcmp(accum, "/") != 0) de_strcat(accum, "/", FM_PATH_MAX);
        de_strcat(accum, seg, FM_PATH_MAX);

        cx += 14;
        int32_t sw = app_measure_text(seg) + 8;
        if (mx < cx + sw) {
            de_strcpy(out_path, accum, max_len);
            return 1;
        }
        cx += sw;
    }
    return 0;
}

int fm_ui_pane_item_hit(const FmState* st, const FmPane* p, int32_t px, int32_t py, int32_t pw, int32_t ph, int32_t mx, int32_t my) {
    if (mx < px || mx >= px + pw || my < py || my >= py + ph) return -1;

    if (st->view_mode == VIEW_ICONS) {
        int32_t cell_w = 96, cell_h = 74;
        int cols = (pw - 16) / cell_w;
        if (cols < 1) cols = 1;
        int col = (mx - px - 8) / cell_w;
        int row = (my - py - 8) / cell_h;
        if (col < 0 || col >= cols || row < 0) return -1;
        int idx = (p->scroll + row) * cols + col;
        return (idx >= 0 && idx < p->filtered_count) ? idx : -1;
    }

    int32_t start_y = (st->view_mode == VIEW_DETAILS) ? (py + 24) : (py + 4);
    if (my < start_y) return -1;
    int row = (my - start_y) / 24;
    int idx = p->scroll + row;
    return (idx >= 0 && idx < p->filtered_count) ? idx : -1;
}

int fm_ui_ctx_hit(const FmState* st, int32_t mx, int32_t my) {
    if (!st->ctx_open) return -1;
    int32_t mw = 136, mh = 8 * 24 + 8;
    if (mx < st->ctx_x || mx >= st->ctx_x + mw || my < st->ctx_y + 4 || my >= st->ctx_y + mh - 4)
        return -1;
    return (my - st->ctx_y - 4) / 24;
}
