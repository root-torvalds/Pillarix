#include "app_gfx.h"

#define TERM_MAX_LINES 26
#define TERM_LINE_LEN  80
#define TERM_HIST_MAX  16
#define TERM_CMD_MAX   128
#define TERM_MAX_TOKS  16
#define EDIT_MAX_SZ    16384

#define VT_ROWS 22
#define VT_COLS 80

static int     term_mode = 0; /* 0 = shell, 1 = edit, 2 = child PTY */
static char    term_lines[TERM_MAX_LINES][TERM_LINE_LEN];
static uint32_t term_colors[TERM_MAX_LINES];
static int     term_count = 0;

static char    term_cwd[128] = "/";
static char    term_cmd[TERM_CMD_MAX];
static int     term_len = 0;
static int     term_cur = 0;
static int     term_shift = 0;
static int     term_ctrl = 0;

static char    term_hist[TERM_HIST_MAX][TERM_CMD_MAX];
static int     term_hist_cnt = 0;
static int     term_hist_idx = 0;
static char    term_draft[TERM_CMD_MAX];

static char    edit_buf[EDIT_MAX_SZ + 1];
static char    edit_path[128];
static int     edit_len = 0;
static int     edit_cur = 0;
static int     edit_scroll = 0;
static int     edit_lshift = 0;
static int     edit_rshift = 0;

/* VT100 / PTY state for running child processes */
static int      child_tid = -1;
static char     vt_chars[VT_ROWS][VT_COLS];
static uint32_t vt_fg[VT_ROWS][VT_COLS];
static uint32_t vt_bg[VT_ROWS][VT_COLS];
static int      vt_cx = 0;
static int      vt_cy = 0;
static uint32_t vt_cur_fg = 0x00F0F0F0u;
static uint32_t vt_cur_bg = 0u;
static int      vt_invert = 0;
static int      vt_esc_state = 0;
static char     vt_esc_buf[32];
static int      vt_esc_len = 0;
static int      vt_used_ansi = 0;
static char     cap_buf[2048];

static const char sc_norm[128] = {
    [0x02] = '1',  [0x03] = '2',  [0x04] = '3',  [0x05] = '4',  [0x06] = '5',
    [0x07] = '6',  [0x08] = '7',  [0x09] = '8',  [0x0A] = '9',  [0x0B] = '0',
    [0x0C] = '-',  [0x0D] = '=',  [0x29] = '`',  [0x1A] = '[',  [0x1B] = ']',
    [0x27] = ';',  [0x28] = '\'', [0x33] = ',',  [0x34] = '.',  [0x35] = '/',
    [0x2B] = '\\', [0x1E] = 'a',  [0x30] = 'b',  [0x2E] = 'c',  [0x20] = 'd',
    [0x12] = 'e',  [0x21] = 'f',  [0x22] = 'g',  [0x23] = 'h',  [0x17] = 'i',
    [0x24] = 'j',  [0x25] = 'k',  [0x26] = 'l',  [0x32] = 'm',  [0x31] = 'n',
    [0x18] = 'o',  [0x19] = 'p',  [0x10] = 'q',  [0x13] = 'r',  [0x1F] = 's',
    [0x14] = 't',  [0x16] = 'u',  [0x2F] = 'v',  [0x11] = 'w',  [0x2D] = 'x',
    [0x15] = 'y',  [0x2C] = 'z',  [0x39] = ' '
};

static const char sc_shft[128] = {
    [0x02] = '!',  [0x03] = '@',  [0x04] = '#',  [0x05] = '$',  [0x06] = '%',
    [0x07] = '^',  [0x08] = '&',  [0x09] = '*',  [0x0A] = '(',  [0x0B] = ')',
    [0x0C] = '_',  [0x0D] = '+',  [0x29] = '~',  [0x1A] = '{',  [0x1B] = '}',
    [0x27] = ':',  [0x28] = '\"', [0x33] = '<',  [0x34] = '>',  [0x35] = '?',
    [0x2B] = '|',  [0x1E] = 'A',  [0x30] = 'B',  [0x2E] = 'C',  [0x20] = 'D',
    [0x12] = 'E',  [0x21] = 'F',  [0x22] = 'G',  [0x23] = 'H',  [0x17] = 'I',
    [0x24] = 'J',  [0x25] = 'K',  [0x26] = 'L',  [0x32] = 'M',  [0x31] = 'N',
    [0x18] = 'O',  [0x19] = 'P',  [0x10] = 'Q',  [0x13] = 'R',  [0x1F] = 'S',
    [0x14] = 'T',  [0x16] = 'U',  [0x2F] = 'V',  [0x11] = 'W',  [0x2D] = 'X',
    [0x15] = 'Y',  [0x2C] = 'Z',  [0x39] = ' '
};

static void term_push(const char* text, uint32_t col) {
    if (term_count >= TERM_MAX_LINES) {
        for (int i = 0; i < TERM_MAX_LINES - 1; i++) {
            de_strcpy(term_lines[i], term_lines[i + 1], TERM_LINE_LEN);
            term_colors[i] = term_colors[i + 1];
        }
        term_count = TERM_MAX_LINES - 1;
    }
    de_strcpy(term_lines[term_count], text, TERM_LINE_LEN);
    term_colors[term_count] = col;
    term_count++;
}

static void u64_hex(uint64_t v, char* out) {
    const char* hex = "0123456789ABCDEF";
    out[0] = '0'; out[1] = 'x';
    int started = 0, pos = 2;
    for (int shift = 60; shift >= 0; shift -= 4) {
        uint8_t d = (uint8_t)((v >> shift) & 0xF);
        if (d != 0 || started || shift == 0) { started = 1; out[pos++] = hex[d]; }
    }
    out[pos] = '\0';
}

static void hist_add(const char* cmd) {
    if (!cmd[0]) return;
    if (term_hist_cnt > 0 && de_strcmp(term_hist[term_hist_cnt - 1], cmd) == 0) {
        term_hist_idx = term_hist_cnt;
        return;
    }
    if (term_hist_cnt < TERM_HIST_MAX) {
        de_strcpy(term_hist[term_hist_cnt++], cmd, TERM_CMD_MAX);
    } else {
        for (int k = 0; k < TERM_HIST_MAX - 1; k++) de_strcpy(term_hist[k], term_hist[k + 1], TERM_CMD_MAX);
        de_strcpy(term_hist[TERM_HIST_MAX - 1], cmd, TERM_CMD_MAX);
    }
    term_hist_idx = term_hist_cnt;
}

static int tokenize(char* cmd, char* argv[], int max_args) {
    int argc = 0, i = 0;
    while (cmd[i] && argc < max_args) {
        while (cmd[i] == ' ' || cmd[i] == '\t') cmd[i++] = '\0';
        if (!cmd[i]) break;
        if (cmd[i] == '"') {
            i++; argv[argc++] = &cmd[i];
            while (cmd[i] && cmd[i] != '"') i++;
            if (cmd[i] == '"') cmd[i++] = '\0';
        } else {
            argv[argc++] = &cmd[i];
            while (cmd[i] && cmd[i] != ' ' && cmd[i] != '\t') i++;
        }
    }
    argv[argc] = 0;
    return argc;
}

static void resolve_path(const char* input, char* out, int max_len) {
    char raw[256]; int r = 0;
    if (!input || !input[0]) { de_strcpy(out, term_cwd, max_len); return; }
    if (input[0] == '/') {
        for (int i = 0; input[i] && r < 254; i++) raw[r++] = input[i];
    } else {
        for (int i = 0; term_cwd[i] && r < 254; i++) raw[r++] = term_cwd[i];
        if (r > 0 && raw[r - 1] != '/' && r < 254) raw[r++] = '/';
        for (int i = 0; input[i] && r < 254; i++) raw[r++] = input[i];
    }
    raw[r] = '\0';
    const char* parts[16]; int depth = 0, idx = 0;
    while (raw[idx]) {
        while (raw[idx] == '/') raw[idx++] = '\0';
        if (!raw[idx]) break;
        const char* seg = &raw[idx];
        while (raw[idx] && raw[idx] != '/') idx++;
        if (de_strcmp(seg, ".") == 0) continue;
        if (de_strcmp(seg, "..") == 0) { if (depth > 0) depth--; }
        else if (depth < 16) parts[depth++] = seg;
    }
    if (depth == 0) { out[0] = '/'; out[1] = '\0'; return; }
    int o = 0;
    for (int d = 0; d < depth; d++) {
        if (o < max_len - 1) out[o++] = '/';
        for (int k = 0; parts[d][k] && o < max_len - 1; k++) out[o++] = parts[d][k];
    }
    out[o] = '\0';
}

static void build_args(char* argv[], int start, int end, char* out, int max_len) {
    int p = 0;
    for (int i = start; i < end; i++) {
        if (i > start && p < max_len - 1) out[p++] = ' ';
        for (int k = 0; argv[i][k] && p < max_len - 1; k++) out[p++] = argv[i][k];
    }
    out[p] = '\0';
}

static int spawn_core(const char* p1, const char* p2, const char* p3, const char* args) {
    int tid = sys_spawn_args(p1, args);
    if (tid < 0 && p2) tid = sys_spawn_args(p2, args);
    if (tid < 0 && p3) tid = sys_spawn_args(p3, args);
    return tid;
}

/* ======================================================================
 * VT100 / ANSI Terminal Emulator for Child Processes
 * ====================================================================== */

static uint32_t vt_ansi_color(int idx, int bright) {
    if (!bright) {
        switch (idx) {
            case 0: return app_rgb(0, 0, 0);
            case 1: return app_rgb(205, 58, 68);
            case 2: return app_rgb(46, 204, 113);
            case 3: return app_rgb(235, 185, 65);
            case 4: return app_rgb(61, 148, 235);
            case 5: return app_rgb(185, 105, 225);
            case 6: return app_rgb(72, 200, 210);
            default: return app_rgb(230, 234, 240);
        }
    } else {
        switch (idx) {
            case 0: return app_rgb(120, 130, 145);
            case 1: return app_rgb(255, 95, 105);
            case 2: return app_rgb(80, 250, 123);
            case 3: return app_rgb(255, 220, 100);
            case 4: return app_rgb(100, 190, 255);
            case 5: return app_rgb(220, 145, 255);
            case 6: return app_rgb(115, 235, 245);
            default: return app_rgb(255, 255, 255);
        }
    }
}

static void vt_clear_screen(void) {
    for (int r = 0; r < VT_ROWS; r++) {
        for (int c = 0; c < VT_COLS; c++) {
            vt_chars[r][c] = ' ';
            vt_fg[r][c] = app_rgb(240, 240, 240);
            vt_bg[r][c] = 0;
        }
    }
}

static void vt_reset(void) {
    vt_clear_screen();
    vt_cx = 0;
    vt_cy = 0;
    vt_cur_fg = app_rgb(240, 240, 240);
    vt_cur_bg = 0;
    vt_invert = 0;
    vt_esc_state = 0;
    vt_esc_len = 0;
    vt_used_ansi = 0;
}

static void vt_scroll_up(void) {
    for (int r = 0; r < VT_ROWS - 1; r++) {
        for (int c = 0; c < VT_COLS; c++) {
            vt_chars[r][c] = vt_chars[r + 1][c];
            vt_fg[r][c] = vt_fg[r + 1][c];
            vt_bg[r][c] = vt_bg[r + 1][c];
        }
    }
    for (int c = 0; c < VT_COLS; c++) {
        vt_chars[VT_ROWS - 1][c] = ' ';
        vt_fg[VT_ROWS - 1][c] = app_rgb(240, 240, 240);
        vt_bg[VT_ROWS - 1][c] = 0;
    }
    vt_cy = VT_ROWS - 1;
}

static void vt_handle_csi(char cmd) {
    int nums[8];
    int cnt = 0, cur = 0, has_num = 0;
    if (vt_esc_len > 0 && vt_esc_buf[0] == '?') {
        vt_used_ansi = 1;
        return;
    }
    for (int i = 0; i < vt_esc_len; i++) {
        char ch = vt_esc_buf[i];
        if (ch >= '0' && ch <= '9') {
            cur = cur * 10 + (ch - '0');
            has_num = 1;
        } else if (ch == ';') {
            if (cnt < 8) nums[cnt++] = has_num ? cur : 0;
            cur = 0; has_num = 0;
        }
    }
    if (has_num || cnt > 0) {
        if (cnt < 8) nums[cnt++] = has_num ? cur : 0;
    }

    if (cmd == 'J') {
        int mode = (cnt > 0) ? nums[0] : 0;
        if (mode == 2) {
            vt_clear_screen();
            vt_cx = 0; vt_cy = 0;
        }
        vt_used_ansi = 1;
    } else if (cmd == 'K') {
        int mode = (cnt > 0) ? nums[0] : 0;
        int start_c = (mode == 2 || mode == 1) ? 0 : vt_cx;
        int end_c = (mode == 1) ? (vt_cx + 1) : VT_COLS;
        if (end_c > VT_COLS) end_c = VT_COLS;
        uint32_t bg = vt_invert ? vt_cur_fg : vt_cur_bg;
        for (int c = start_c; c < end_c; c++) {
            vt_chars[vt_cy][c] = ' ';
            vt_fg[vt_cy][c] = vt_cur_fg;
            vt_bg[vt_cy][c] = bg;
        }
        vt_used_ansi = 1;
    } else if (cmd == 'D') {
        int n = (cnt > 0 && nums[0] > 0) ? nums[0] : 1;
        vt_cx -= n;
        if (vt_cx < 0) vt_cx = 0;
        vt_used_ansi = 1;
    } else if (cmd == 'C') {
        int n = (cnt > 0 && nums[0] > 0) ? nums[0] : 1;
        vt_cx += n;
        if (vt_cx >= VT_COLS) vt_cx = VT_COLS - 1;
        vt_used_ansi = 1;
    } else if (cmd == 'A') {
        int n = (cnt > 0 && nums[0] > 0) ? nums[0] : 1;
        vt_cy -= n;
        if (vt_cy < 0) vt_cy = 0;
        vt_used_ansi = 1;
    } else if (cmd == 'B') {
        int n = (cnt > 0 && nums[0] > 0) ? nums[0] : 1;
        vt_cy += n;
        if (vt_cy >= VT_ROWS) vt_cy = VT_ROWS - 1;
        vt_used_ansi = 1;
    } else if (cmd == 'G') {
        int col = (cnt > 0 && nums[0] > 0) ? nums[0] : 1;
        vt_cx = col - 1;
        if (vt_cx < 0) vt_cx = 0;
        if (vt_cx >= VT_COLS) vt_cx = VT_COLS - 1;
        vt_used_ansi = 1;
    } else if (cmd == 'H' || cmd == 'f') {
        int row = (cnt >= 1 && nums[0] > 0) ? nums[0] : 1;
        int col = (cnt >= 2 && nums[1] > 0) ? nums[1] : 1;
        vt_cy = row - 1;
        vt_cx = col - 1;
        if (vt_cy < 0) vt_cy = 0;
        if (vt_cy >= VT_ROWS) vt_cy = VT_ROWS - 1;
        if (vt_cx < 0) vt_cx = 0;
        if (vt_cx >= VT_COLS) vt_cx = VT_COLS - 1;
        vt_used_ansi = 1;
    } else if (cmd == 'm') {
        if (cnt == 0) {
            vt_cur_fg = app_rgb(240, 240, 240);
            vt_cur_bg = 0;
            vt_invert = 0;
            return;
        }
        for (int k = 0; k < cnt; k++) {
            int p = nums[k];
            if (p == 0) { vt_cur_fg = app_rgb(240, 240, 240); vt_cur_bg = 0; vt_invert = 0; }
            else if (p == 7) vt_invert = 1;
            else if (p == 27) vt_invert = 0;
            else if (p >= 30 && p <= 37) vt_cur_fg = vt_ansi_color(p - 30, 0);
            else if (p == 39) vt_cur_fg = app_rgb(240, 240, 240);
            else if (p >= 40 && p <= 47) vt_cur_bg = vt_ansi_color(p - 40, 0);
            else if (p == 49) vt_cur_bg = 0;
            else if (p >= 90 && p <= 97) vt_cur_fg = vt_ansi_color(p - 90, 1);
        }
    }
}

static void vt_feed(const char* data, int n) {
    for (int i = 0; i < n; i++) {
        uint8_t b = (uint8_t)data[i];
        if (vt_esc_state == 1) {
            if (b == '[') { vt_esc_state = 2; vt_esc_len = 0; }
            else vt_esc_state = 0;
            continue;
        } else if (vt_esc_state == 2) {
            if (b >= 0x40 && b <= 0x7E) {
                vt_handle_csi((char)b);
                vt_esc_state = 0; vt_esc_len = 0;
            } else if (vt_esc_len < 31) {
                vt_esc_buf[vt_esc_len++] = (char)b;
            }
            continue;
        }

        if (b == 0x1B) {
            vt_esc_state = 1;
        } else if (b == '\r') {
            vt_cx = 0;
        } else if (b == '\n') {
            vt_cx = 0;
            vt_cy++;
            if (vt_cy >= VT_ROWS) vt_scroll_up();
        } else if (b == '\b' || b == 127) {
            if (vt_cx > 0) vt_cx--;
        } else if (b == '\t') {
            int next = (vt_cx + 4) & ~3;
            while (vt_cx < next && vt_cx < VT_COLS) vt_cx++;
        } else if (b >= 32 && b < 127) {
            if (vt_cx >= VT_COLS) {
                vt_cx = 0;
                vt_cy++;
                if (vt_cy >= VT_ROWS) vt_scroll_up();
            }
            uint32_t fg = vt_invert ? (vt_cur_bg ? vt_cur_bg : app_rgb(0, 0, 0)) : vt_cur_fg;
            uint32_t bg = vt_invert ? vt_cur_fg : vt_cur_bg;
            vt_chars[vt_cy][vt_cx] = (char)b;
            vt_fg[vt_cy][vt_cx] = fg;
            vt_bg[vt_cy][vt_cx] = bg;
            vt_cx++;
        }
    }
}

static void render_vt(DeWindowIpc* ipc) {
    int32_t w = ipc->win_w, h = ipc->win_h;
    app_begin(ipc);
    app_fill_rect(ipc, 0, 0, w, h, app_rgb(0, 0, 0));

    for (int r = 0; r < VT_ROWS; r++) {
        int32_t y = 20 + r * 20;
        int32_t px = 10;
        int c = 0;
        while (c < VT_COLS) {
            uint32_t fg = vt_fg[r][c];
            uint32_t bg = vt_bg[r][c];
            char run[64];
            int rlen = 0, has_vis = 0;
            int32_t run_w = 0;
            while (c < VT_COLS && rlen < 60 && vt_fg[r][c] == fg && vt_bg[r][c] == bg) {
                char ch = vt_chars[r][c];
                run[rlen++] = ch;
                if (ch != ' ') has_vis = 1;
                run_w += app_char_adv(ch);
                c++;
            }
            run[rlen] = '\0';
            if (bg != 0) {
                app_fill_rect(ipc, px, y - 15, run_w, 20, bg);
            }
            if (has_vis) {
                app_draw_text(ipc, run, px, y,
                              (uint8_t)((fg >> 16) & 0xFF),
                              (uint8_t)((fg >> 8) & 0xFF),
                              (uint8_t)(fg & 0xFF));
            }
            px += run_w;
        }
    }

    int32_t cur_px = 10;
    for (int c = 0; c < vt_cx && c < VT_COLS; c++) cur_px += app_char_adv(vt_chars[vt_cy][c]);
    app_fill_rect(ipc, cur_px, 20 + vt_cy * 20 - 14, 2, 18, app_rgb(0, 255, 255));
    app_commit(ipc);
}

static void pty_send_scancode(int sc) {
    if (sc == 0x2A || sc == 0x36) { term_shift = 1; return; }
    if (sc == 0xAA || sc == 0xB6) { term_shift = 0; return; }
    if (sc == 0x1D) { term_ctrl = 1; return; }
    if (sc == 0x9D) { term_ctrl = 0; return; }
    if (sc & 0x80) return;

    char seq[8];
    int len = 0;
    if (sc == 0x01) { seq[0] = 27; len = 1; }
    else if (sc == 0x1C) { seq[0] = '\r'; len = 1; }
    else if (sc == 0x0E) { seq[0] = 127; len = 1; }
    else if (sc == 0x0F) { seq[0] = '\t'; len = 1; }
    else if (sc == 0x48) { seq[0] = 27; seq[1] = '['; seq[2] = 'A'; len = 3; }
    else if (sc == 0x50) { seq[0] = 27; seq[1] = '['; seq[2] = 'B'; len = 3; }
    else if (sc == 0x4D) { seq[0] = 27; seq[1] = '['; seq[2] = 'C'; len = 3; }
    else if (sc == 0x4B) { seq[0] = 27; seq[1] = '['; seq[2] = 'D'; len = 3; }
    else if (sc == 0x47) { seq[0] = 27; seq[1] = '['; seq[2] = 'H'; len = 3; }
    else if (sc == 0x4F) { seq[0] = 27; seq[1] = '['; seq[2] = 'F'; len = 3; }
    else if (sc == 0x53) { seq[0] = 27; seq[1] = '['; seq[2] = '3'; seq[3] = '~'; len = 4; }
    else if (sc == 0x49) { seq[0] = 27; seq[1] = '['; seq[2] = '5'; seq[3] = '~'; len = 4; }
    else if (sc == 0x51) { seq[0] = 27; seq[1] = '['; seq[2] = '6'; seq[3] = '~'; len = 4; }
    else if (sc < 128) {
        char c = term_shift ? sc_shft[sc] : sc_norm[sc];
        if (c != 0) {
            if (term_ctrl && c >= 'a' && c <= 'z') c = (char)(c - 'a' + 1);
            else if (term_ctrl && c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 1);
            seq[0] = c;
            len = 1;
        }
    }
    if (len > 0) sys_out_capture(3, seq, (uint64_t)len);
}

static void start_fg_child(int tid) {
    child_tid = tid;
    term_mode = 2;
}

static void finish_fg_child(void) {
    for (;;) {
        int n = sys_out_capture(2, cap_buf, sizeof(cap_buf));
        if (n <= 0) break;
        vt_feed(cap_buf, n);
    }
    uint64_t code = sys_wait(child_tid);
    sys_out_capture(0, 0, 0);

    if (!vt_used_ansi) {
        for (int r = 0; r < VT_ROWS; r++) {
            int last = -1;
            for (int c = 0; c < VT_COLS; c++) {
                if (vt_chars[r][c] != ' ') last = c;
            }
            if (last >= 0) {
                char line[TERM_LINE_LEN];
                int len = (last + 1 < TERM_LINE_LEN) ? (last + 1) : (TERM_LINE_LEN - 1);
                for (int c = 0; c < len; c++) line[c] = vt_chars[r][c];
                line[len] = '\0';
                term_push(line, app_rgb(240, 240, 240));
            }
        }
    }
    if (code != 0) {
        char hb[24], row[TERM_LINE_LEN];
        u64_hex(code, hb);
        de_strcpy(row, "exit: ", TERM_LINE_LEN);
        de_strcat(row, hb, TERM_LINE_LEN);
        term_push(row, app_rgb(255, 255, 0));
    }
    child_tid = -1;
    term_mode = 0;
}

/* ======================================================================
 * Built-in Editor & Shell
 * ====================================================================== */

static void edit_get_lc(int pos, int* out_line, int* out_col) {
    int line = 0, col = 0;
    for (int i = 0; i < pos; i++) { if (edit_buf[i] == '\n') { line++; col = 0; } else col++; }
    *out_line = line; *out_col = col;
}

static int edit_find_pos(int target_line, int target_col) {
    int line = 0, i = 0;
    while (i < edit_len && line < target_line) { if (edit_buf[i] == '\n') line++; i++; }
    int col = 0;
    while (i < edit_len && edit_buf[i] != '\n' && col < target_col) { i++; col++; }
    return i;
}

static void edit_open(const char* path) {
    de_strcpy(edit_path, path, sizeof(edit_path));
    int r = fs_read(edit_path, edit_buf, EDIT_MAX_SZ);
    edit_len = (r > 0) ? r : 0;
    edit_buf[edit_len] = '\0';
    edit_cur = edit_len;
    edit_scroll = 0; edit_lshift = 0; edit_rshift = 0;
    term_mode = 1;
}

static void edit_handle_sc(int sc) {
    if (sc == 0x2A) { edit_lshift = 1; return; }
    if (sc == 0xAA) { edit_lshift = 0; return; }
    if (sc == 0x36) { edit_rshift = 1; return; }
    if (sc == 0xB6) { edit_rshift = 0; return; }
    if (sc & 0x80) return;

    int cur_line = 0, cur_col = 0;
    edit_get_lc(edit_cur, &cur_line, &cur_col);

    if (sc == 0x01) {
        term_mode = 0;
        term_push("Edit cancelled.", app_rgb(255, 255, 0));
        return;
    }
    if (sc == 0x1C) {
        if (edit_rshift) {
            int wres = fs_write(edit_path, edit_buf, (uint64_t)edit_len);
            term_mode = 0;
            term_push(wres == 0 ? "File saved successfully." : "Error saving file.",
                      wres == 0 ? app_rgb(0, 255, 100) : app_rgb(255, 80, 80));
            return;
        }
        if (edit_len < EDIT_MAX_SZ) {
            for (int k = edit_len; k > edit_cur; k--) edit_buf[k] = edit_buf[k - 1];
            edit_buf[edit_cur++] = '\n'; edit_buf[++edit_len] = '\0';
        }
    } else if (sc == 0x0E) {
        if (edit_cur > 0) {
            for (int k = edit_cur - 1; k < edit_len - 1; k++) edit_buf[k] = edit_buf[k + 1];
            edit_len--; edit_cur--; edit_buf[edit_len] = '\0';
        }
    } else if (sc == 0x53) {
        if (edit_cur < edit_len) {
            for (int k = edit_cur; k < edit_len - 1; k++) edit_buf[k] = edit_buf[k + 1];
            edit_len--; edit_buf[edit_len] = '\0';
        }
    } else if (sc == 0x4B) { if (edit_cur > 0) edit_cur--; }
    else if (sc == 0x4D) { if (edit_cur < edit_len) edit_cur++; }
    else if (sc == 0x48) { if (cur_line > 0) edit_cur = edit_find_pos(cur_line - 1, cur_col); }
    else if (sc == 0x50) { edit_cur = edit_find_pos(cur_line + 1, cur_col); }
    else if (sc == 0x47) { edit_cur = edit_find_pos(cur_line, 0); }
    else if (sc == 0x4F) { edit_cur = edit_find_pos(cur_line, 100000); }
    else if (sc == 0x0F) {
        for (int t = 0; t < 4 && edit_len < EDIT_MAX_SZ; t++) {
            for (int k = edit_len; k > edit_cur; k--) edit_buf[k] = edit_buf[k - 1];
            edit_buf[edit_cur++] = ' '; edit_buf[++edit_len] = '\0';
        }
    } else if (sc < 128) {
        char c = (edit_lshift || edit_rshift) ? sc_shft[sc] : sc_norm[sc];
        if (c != 0 && edit_len < EDIT_MAX_SZ) {
            for (int k = edit_len; k > edit_cur; k--) edit_buf[k] = edit_buf[k - 1];
            edit_buf[edit_cur++] = c; edit_buf[++edit_len] = '\0';
        }
    }
}

static void render_edit(DeWindowIpc* ipc) {
    int32_t w = ipc->win_w, h = ipc->win_h;
    int32_t vis_rows = (h - 44) / 20;
    if (vis_rows < 1) vis_rows = 1;

    int cur_line = 0, cur_col = 0;
    edit_get_lc(edit_cur, &cur_line, &cur_col);
    if (cur_line < edit_scroll) edit_scroll = cur_line;
    if (cur_line >= edit_scroll + vis_rows) edit_scroll = cur_line - vis_rows + 1;

    app_begin(ipc);
    app_fill_rect(ipc, 0, 0, w, h, app_rgb(16, 18, 24));
    app_fill_rect(ipc, 0, 0, w, 28, app_rgb(28, 32, 42));
    app_draw_text(ipc, "EDIT", 10, 19, 80, 210, 255);
    app_draw_text(ipc, edit_path, 64, 19, 235, 235, 240);

    char pos[32], n1[12], n2[12];
    de_itoa(cur_line + 1, n1); de_itoa(cur_col + 1, n2);
    de_strcpy(pos, "L:", 32); de_strcat(pos, n1, 32);
    de_strcat(pos, " C:", 32); de_strcat(pos, n2, 32);
    app_draw_text(ipc, pos, w - 330, 19, 150, 240, 150);
    app_draw_text(ipc, "RShift+Enter: Save | ESC: Exit", w - 235, 19, 170, 180, 200);

    int line = 0, i = 0, top_y = 46;
    while (i < edit_len) {
        int start = i;
        while (i < edit_len && edit_buf[i] != '\n') i++;
        if (line >= edit_scroll && line < edit_scroll + vis_rows) {
            char lstr[64];
            int copy_n = i - start;
            if (copy_n > 63) copy_n = 63;
            for (int k = 0; k < copy_n; k++) lstr[k] = edit_buf[start + k];
            lstr[copy_n] = '\0';
            uint8_t cr = 235, cg = 235, cb = 240;
            if (copy_n > 0 && lstr[0] == '#') { cr = 200; cg = 130; cb = 255; }
            else if (copy_n > 1 && lstr[0] == '/' && lstr[1] == '/') { cr = 120; cg = 135; cb = 150; }
            app_draw_text(ipc, lstr, 10, top_y + (line - edit_scroll) * 20, cr, cg, cb);
        }
        if (i < edit_len && edit_buf[i] == '\n') i++;
        line++;
        if (line >= edit_scroll + vis_rows) break;
    }

    int32_t cur_sx = 10;
    int ls = edit_find_pos(cur_line, 0);
    for (int k = ls; k < edit_cur && k < edit_len && edit_buf[k] != '\n'; k++) cur_sx += app_char_adv(edit_buf[k]);
    int32_t cur_sy = top_y + (cur_line - edit_scroll) * 20;
    app_fill_rect(ipc, cur_sx, cur_sy - 14, 2, 18, app_rgb(0, 255, 255));
    app_commit(ipc);
}

static void term_exec(char* raw) {
    char echo_line[TERM_LINE_LEN];
    de_strcpy(echo_line, term_cwd, TERM_LINE_LEN);
    de_strcat(echo_line, "> ", TERM_LINE_LEN);
    de_strcat(echo_line, raw, TERM_LINE_LEN);
    term_push(echo_line, app_rgb(100, 200, 255));

    char* argv[TERM_MAX_TOKS];
    int argc = tokenize(raw, argv, TERM_MAX_TOKS);
    if (argc == 0) return;

    if (de_strcmp(argv[0], "help") == 0) {
        term_push("Available commands:", app_rgb(200, 200, 200));
        term_push("  ver, clear, reboot, shutdown, pwd, cd, ls, cat", app_rgb(155, 165, 180));
        term_push("  touch, mkdir, rm, edit, cc, math, cores, ps", app_rgb(155, 165, 180));
        term_push("  ./name [args] [&] - Run program", app_rgb(155, 165, 180));
        return;
    }
    if (de_strcmp(argv[0], "ver") == 0) { term_push("Pillarix OS v4L-RC (User Space Shell)", app_rgb(0, 255, 100)); return; }
    if (de_strcmp(argv[0], "clear") == 0) { term_count = 0; return; }
    if (de_strcmp(argv[0], "reboot") == 0) { sys_reboot(); return; }
    if (de_strcmp(argv[0], "shutdown") == 0) { sys_shutdown(); return; }
    if (de_strcmp(argv[0], "pwd") == 0) { term_push(term_cwd, app_rgb(255, 255, 255)); return; }
    if (de_strcmp(argv[0], "cd") == 0) {
        char res[128]; resolve_path(argc > 1 ? argv[1] : "/", res, sizeof(res));
        if (!fs_is_dir(res)) term_push("cd: No such directory", app_rgb(255, 80, 80));
        else de_strcpy(term_cwd, res, sizeof(term_cwd));
        return;
    }
    if (de_strcmp(argv[0], "ls") == 0) {
        static PxDirEntry entries[32];
        char res[128]; resolve_path(argc > 1 ? argv[1] : "", res, sizeof(res));
        int cnt = fs_list(res, entries, 32);
        if (cnt < 0) { term_push("ls: failed or not a directory", app_rgb(255, 80, 80)); return; }
        for (int i = 0; i < cnt; i++) {
            if (de_strcmp(entries[i].name, ".") == 0) continue;
            char line[TERM_LINE_LEN]; de_strcpy(line, entries[i].name, TERM_LINE_LEN);
            if (entries[i].file_type == 2) de_strcat(line, "/", TERM_LINE_LEN);
            term_push(line, entries[i].file_type == 2 ? app_rgb(100, 200, 255) : app_rgb(255, 255, 255));
        }
        return;
    }
    if (de_strcmp(argv[0], "cat") == 0) {
        if (argc < 2) { term_push("Usage: cat <file>", app_rgb(255, 80, 80)); return; }
        static char fbuf[1024];
        char res[128]; resolve_path(argv[1], res, sizeof(res));
        int n = fs_read(res, fbuf, sizeof(fbuf) - 1);
        if (n < 0) { term_push("cat: failed to read file", app_rgb(255, 80, 80)); return; }
        if (n == 0) { term_push("cat: empty file", app_rgb(255, 255, 0)); return; }
        char lbuf[TERM_LINE_LEN]; int lp = 0;
        for (int i = 0; i < n; i++) {
            if (fbuf[i] == '\n' || lp >= TERM_LINE_LEN - 2) {
                lbuf[lp] = '\0'; term_push(lbuf, app_rgb(240, 240, 240)); lp = 0;
            } else if ((unsigned char)fbuf[i] >= 32) lbuf[lp++] = fbuf[i];
        }
        if (lp > 0) { lbuf[lp] = '\0'; term_push(lbuf, app_rgb(240, 240, 240)); }
        return;
    }
    if (de_strcmp(argv[0], "touch") == 0) {
        if (argc < 2) { term_push("Usage: touch <file>", app_rgb(255, 80, 80)); return; }
        char res[128]; resolve_path(argv[1], res, sizeof(res));
        int r = fs_write(res, "", 0);
        term_push(r == 0 ? "File created" : "touch: error", r == 0 ? app_rgb(0, 255, 0) : app_rgb(255, 80, 80));
        return;
    }
    if (de_strcmp(argv[0], "mkdir") == 0) {
        if (argc < 2) { term_push("Usage: mkdir <dir>", app_rgb(255, 80, 80)); return; }
        char res[128]; resolve_path(argv[1], res, sizeof(res));
        int r = fs_mkdir(res);
        term_push(r == 0 ? "Directory created" : "mkdir: error", r == 0 ? app_rgb(0, 255, 0) : app_rgb(255, 80, 80));
        return;
    }
    if (de_strcmp(argv[0], "rm") == 0) {
        if (argc < 2) { term_push("Usage: rm <path>", app_rgb(255, 80, 80)); return; }
        char res[128]; resolve_path(argv[1], res, sizeof(res));
        int r = fs_remove(res);
        if (r == 0) term_push("Removed successfully", app_rgb(0, 255, 0));
        else if (r == -21) term_push("rm: directory not empty", app_rgb(255, 80, 80));
        else term_push("rm: failed to remove", app_rgb(255, 80, 80));
        return;
    }
    if (de_strcmp(argv[0], "edit") == 0) {
        if (argc < 2) { term_push("Usage: edit <file>", app_rgb(255, 80, 80)); return; }
        char res[128]; resolve_path(argv[1], res, sizeof(res));
        edit_open(res);
        return;
    }
    if (de_strcmp(argv[0], "cc") == 0) {
        if (argc < 2) { term_push("Usage: cc <source.c> [out]", app_rgb(255, 80, 80)); return; }
        char args[256]; build_args(argv, 1, argc, args, sizeof(args));
        vt_reset();
        sys_out_capture(1, 0, 0);
        int tid = spawn_core("/apps/core/cc", "/cc.plx", "/cc", args);
        if (tid < 0) { sys_out_capture(0, 0, 0); term_push("cc: not found", app_rgb(255, 80, 80)); }
        else start_fg_child(tid);
        return;
    }
    if (de_strcmp(argv[0], "math") == 0) {
        if (argc < 2) { term_push("Usage: math <expr>", app_rgb(255, 80, 80)); return; }
        char args[256]; build_args(argv, 1, argc, args, sizeof(args));
        vt_reset();
        sys_out_capture(1, 0, 0);
        int tid = spawn_core("/apps/core/math", "/math.plx", "/math", args);
        if (tid < 0) { sys_out_capture(0, 0, 0); term_push("math: not found", app_rgb(255, 80, 80)); }
        else start_fg_child(tid);
        return;
    }
    if (de_strcmp(argv[0], "cores") == 0) {
        PxCpuInfo cpus[8]; int n = sys_cores(cpus, 8);
        for (int c = 0; c < n; c++) {
            char row[TERM_LINE_LEN], b1[12], b2[12], b3[24];
            de_itoa(cpus[c].cpu_id, b1); de_itoa(cpus[c].task_count, b2); u64_hex(cpus[c].ticks, b3);
            de_strcpy(row, "CPU #", TERM_LINE_LEN); de_strcat(row, b1, TERM_LINE_LEN);
            de_strcat(row, "  tasks:", TERM_LINE_LEN); de_strcat(row, b2, TERM_LINE_LEN);
            de_strcat(row, "  ticks:", TERM_LINE_LEN); de_strcat(row, b3, TERM_LINE_LEN);
            term_push(row, app_rgb(100, 200, 255));
        }
        return;
    }
    if (de_strcmp(argv[0], "ps") == 0) {
        PxTaskInfo list[16]; int cnt = sys_ps(list, 16);
        for (int t = 0; t < cnt; t++) {
            char row[TERM_LINE_LEN], b1[12], b2[12];
            de_itoa(list[t].id, b1); de_itoa(list[t].cpu_id, b2);
            de_strcpy(row, "PID ", TERM_LINE_LEN); de_strcat(row, b1, TERM_LINE_LEN);
            de_strcat(row, "  CPU ", TERM_LINE_LEN); de_strcat(row, b2, TERM_LINE_LEN);
            de_strcat(row, "  ", TERM_LINE_LEN); de_strcat(row, list[t].name, TERM_LINE_LEN);
            term_push(row, app_rgb(0, 255, 100));
        }
        return;
    }
    if (argv[0][0] == '.' && argv[0][1] == '/') {
        int bg = (argc > 1 && de_strcmp(argv[argc - 1], "&") == 0) ? 1 : 0;
        int arg_end = bg ? (argc - 1) : argc;
        char args[256]; args[0] = '\0';
        if (arg_end > 1) build_args(argv, 1, arg_end, args, sizeof(args));
        char res[128]; resolve_path(argv[0] + 2, res, sizeof(res));
        if (!bg) {
            vt_reset();
            sys_out_capture(1, 0, 0);
        }
        int tid = sys_spawn_args(res, args[0] ? args : 0);
        if (tid < 0) {
            if (!bg) sys_out_capture(0, 0, 0);
            term_push("./: failed to spawn program", app_rgb(255, 80, 80));
            return;
        }
        if (bg) { term_push("Started in background", app_rgb(0, 255, 100)); return; }
        start_fg_child(tid);
        return;
    }

    term_push("Unknown command (type 'help')", app_rgb(255, 80, 80));
}

static void handle_scancode(int sc) {
    if (term_mode == 1) { edit_handle_sc(sc); return; }
    if (term_mode == 2) { pty_send_scancode(sc); return; }
    if (sc == 0x2A || sc == 0x36) { term_shift = 1; return; }
    if (sc == 0xAA || sc == 0xB6) { term_shift = 0; return; }
    if (sc == 0x1D) { term_ctrl = 1; return; }
    if (sc == 0x9D) { term_ctrl = 0; return; }
    if (sc & 0x80) return;

    if (sc == 0x4B) { if (term_cur > 0) term_cur--; }
    else if (sc == 0x4D) { if (term_cur < term_len) term_cur++; }
    else if (sc == 0x48) {
        if (term_hist_cnt > 0 && term_hist_idx > 0) {
            if (term_hist_idx == term_hist_cnt) { term_cmd[term_len] = '\0'; de_strcpy(term_draft, term_cmd, TERM_CMD_MAX); }
            term_hist_idx--; de_strcpy(term_cmd, term_hist[term_hist_idx], TERM_CMD_MAX);
            term_len = de_strlen(term_cmd); term_cur = term_len;
        }
    } else if (sc == 0x50) {
        if (term_hist_idx < term_hist_cnt) {
            term_hist_idx++;
            if (term_hist_idx == term_hist_cnt) de_strcpy(term_cmd, term_draft, TERM_CMD_MAX);
            else de_strcpy(term_cmd, term_hist[term_hist_idx], TERM_CMD_MAX);
            term_len = de_strlen(term_cmd); term_cur = term_len;
        }
    } else if (sc == 0x53) {
        if (term_cur < term_len) {
            for (int k = term_cur; k < term_len - 1; k++) term_cmd[k] = term_cmd[k + 1];
            term_cmd[--term_len] = '\0';
        }
    } else if (sc == 0x0E) {
        if (term_cur > 0) {
            for (int k = term_cur - 1; k < term_len - 1; k++) term_cmd[k] = term_cmd[k + 1];
            term_len--; term_cur--; term_cmd[term_len] = '\0';
        }
    } else if (sc == 0x1C) {
        if (term_len > 0) {
            term_cmd[term_len] = '\0'; hist_add(term_cmd); term_draft[0] = '\0'; term_exec(term_cmd);
        } else {
            char e[TERM_LINE_LEN]; de_strcpy(e, term_cwd, TERM_LINE_LEN); de_strcat(e, ">", TERM_LINE_LEN);
            term_push(e, app_rgb(100, 200, 255));
        }
        term_len = 0; term_cur = 0; term_cmd[0] = '\0';
    } else if (sc < 128) {
        char c = term_shift ? sc_shft[sc] : sc_norm[sc];
        if (c != 0 && term_len < TERM_CMD_MAX - 2) {
            for (int k = term_len; k > term_cur; k--) term_cmd[k] = term_cmd[k - 1];
            term_cmd[term_cur++] = c; term_cmd[++term_len] = '\0';
        }
    }
}

static void render_shell(DeWindowIpc* ipc) {
    int32_t w = ipc->win_w, h = ipc->win_h;
    app_begin(ipc);
    app_fill_rect(ipc, 0, 0, w, h, app_rgb(0, 0, 0));

    int max_vis = (h - 32) / 20;
    if (max_vis < 1) max_vis = 1;
    int start = (term_count > max_vis) ? (term_count - max_vis) : 0;

    int32_t y = 20;
    for (int i = start; i < term_count; i++) {
        uint32_t c = term_colors[i];
        app_draw_text(ipc, term_lines[i], 10, y, (uint8_t)((c >> 16) & 0xFF), (uint8_t)((c >> 8) & 0xFF), (uint8_t)(c & 0xFF));
        y += 20;
    }

    int32_t px = 10;
    app_draw_text(ipc, term_cwd, px, y, 100, 200, 255);
    px += app_measure_text(term_cwd);
    px += app_draw_char(ipc, '>', px, y, 255, 255, 255) + 4;

    char pbuf[TERM_CMD_MAX + 4];
    int p = 0;
    for (int i = 0; i < term_len && p < TERM_CMD_MAX; i++) {
        if (i == term_cur) pbuf[p++] = '_';
        pbuf[p++] = term_cmd[i];
    }
    if (term_cur >= term_len) pbuf[p++] = '_';
    pbuf[p] = '\0';
    app_draw_text(ipc, pbuf, px, y, 255, 255, 255);
    app_commit(ipc);
}

int main(int argc, char** argv) {
    DeWindowIpc* ipc = app_connect_ipc(argc, argv, 800, 470, "Konsole");
    if (!ipc) return 1;

    app_font_init();
    ipc->ev_read_idx = ipc->ev_write_idx;
    int32_t last_w = ipc->win_w, last_h = ipc->win_h;

    vt_reset();
    sys_out_capture(1, 0, 0);
    int msh_tid = spawn_core("/apps/core/msh", "/msh.plx", "/msh", "--no-autostart");
    if (msh_tid >= 0) {
        start_fg_child(msh_tid);
        render_vt(ipc);
    } else {
        sys_out_capture(0, 0, 0);
        term_push("Pillarix User-Space Shell ready.", app_rgb(0, 255, 100));
        render_shell(ipc);
    }

    while (!ipc->close_req) {
        bool dirty = false;
        if (ipc->win_w != last_w || ipc->win_h != last_h) {
            last_w = ipc->win_w; last_h = ipc->win_h;
            dirty = true;
        }
        while (ipc->ev_read_idx != ipc->ev_write_idx) {
            uint32_t ri = ipc->ev_read_idx & 63u;
            uint8_t etype = ipc->ev_ring[ri].type;
            int32_t esc = ipc->ev_ring[ri].scancode;
            ipc->ev_read_idx++;
            if (etype == 4) {
                handle_scancode(esc);
                dirty = true;
            }
        }
        if (term_mode == 2 && child_tid >= 0) {
            int n = sys_out_capture(2, cap_buf, sizeof(cap_buf));
            if (n > 0) {
                vt_feed(cap_buf, n);
                dirty = true;
            }
            PxTaskInfo list[128];
            int cnt = sys_ps(list, 128);
            int alive = 0;
            for (int i = 0; i < cnt; i++) {
                if (list[i].id == child_tid) {
                    if (list[i].state != 2) alive = 1;
                    break;
                }
            }
            if (!alive) {
                finish_fg_child();
                dirty = true;
            }
        }
        if (dirty) {
            if (term_mode == 1) render_edit(ipc);
            else if (term_mode == 2) render_vt(ipc);
            else render_shell(ipc);
            sys_yield();
        } else {
            sys_sleep_ms(10);
        }
    }
    if (term_mode == 2 && child_tid >= 0) {
        sys_out_capture(0, 0, 0);
    }
    return 0;
}
