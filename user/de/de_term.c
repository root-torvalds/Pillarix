#include "de_term.h"
#include "de_gfx.h"
#define PX_USER_GFX
#include "px.h"

#define TERM_MAX_LINES 24
#define TERM_LINE_LEN  80
#define TERM_HIST_MAX  16
#define TERM_CMD_MAX   128
#define TERM_MAX_TOKS  16
#define EDIT_MAX_SZ    16384

/* Режимы песочницы терминала: обычная оболочка sh или встроенный редактор edit */
static int     term_mode = 0; /* 0 = sh, 1 = edit */

static char    term_lines[TERM_MAX_LINES][TERM_LINE_LEN];
static DeColor term_colors[TERM_MAX_LINES];
static int     term_count = 0;

static char    term_cwd[128] = "/";
static char    term_cmd[TERM_CMD_MAX];
static int     term_len = 0;
static int     term_cur = 0;
static int     term_shift = 0;
static bool    term_ready = false;

static char    term_hist[TERM_HIST_MAX][TERM_CMD_MAX];
static int     term_hist_cnt = 0;
static int     term_hist_idx = 0;
static char    term_draft[TERM_CMD_MAX];

/* Состояние встроенного редактора edit (внутри окна терминала) */
static char    edit_buf[EDIT_MAX_SZ + 1];
static char    edit_path[128];
static int     edit_len = 0;
static int     edit_cur = 0;
static int     edit_scroll = 0;
static int     edit_lshift = 0;
static int     edit_rshift = 0;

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

static void term_push(const char* text, DeColor c) {
    if (term_count >= TERM_MAX_LINES) {
        for (int i = 0; i < TERM_MAX_LINES - 1; i++) {
            de_strcpy(term_lines[i], term_lines[i + 1], TERM_LINE_LEN);
            term_colors[i] = term_colors[i + 1];
        }
        term_count = TERM_MAX_LINES - 1;
    }
    de_strcpy(term_lines[term_count], text, TERM_LINE_LEN);
    term_colors[term_count] = c;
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
            i++;
            argv[argc++] = &cmd[i];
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
    char raw[256];
    int r = 0;
    if (!input || !input[0]) { de_strcpy(out, term_cwd, max_len); return; }
    if (input[0] == '/') {
        for (int i = 0; input[i] && r < 254; i++) raw[r++] = input[i];
    } else {
        for (int i = 0; term_cwd[i] && r < 254; i++) raw[r++] = term_cwd[i];
        if (r > 0 && raw[r - 1] != '/' && r < 254) raw[r++] = '/';
        for (int i = 0; input[i] && r < 254; i++) raw[r++] = input[i];
    }
    raw[r] = '\0';

    const char* parts[16];
    int depth = 0, idx = 0;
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

/* ==================== Встроенный песочный EDIT ==================== */
static int str_eq_len(const char* s, int len, const char* lit) {
    int i = 0;
    while (i < len && lit[i]) { if (s[i] != lit[i]) return 0; i++; }
    return i == len && lit[i] == '\0';
}
static int is_ident_start(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
static int is_ident_char(char c) { return is_ident_start(c) || (c >= '0' && c <= '9'); }
static int is_digit_char(char c) { return (c >= '0' && c <= '9'); }

static int is_c_kw(const char* s, int len) {
    if (str_eq_len(s, len, "int") || str_eq_len(s, len, "char") || str_eq_len(s, len, "void") ||
        str_eq_len(s, len, "long") || str_eq_len(s, len, "if") || str_eq_len(s, len, "else") ||
        str_eq_len(s, len, "while") || str_eq_len(s, len, "for") || str_eq_len(s, len, "return") ||
        str_eq_len(s, len, "break") || str_eq_len(s, len, "continue") || str_eq_len(s, len, "struct") ||
        str_eq_len(s, len, "typedef") || str_eq_len(s, len, "static") || str_eq_len(s, len, "const") ||
        str_eq_len(s, len, "uint8_t") || str_eq_len(s, len, "uint32_t") || str_eq_len(s, len, "uint64_t") ||
        str_eq_len(s, len, "bool") || str_eq_len(s, len, "true") || str_eq_len(s, len, "false")) return 1;
    return 0;
}

static int is_c_api(const char* s, int len) {
    if (str_eq_len(s, len, "main") || str_eq_len(s, len, "printf") || str_eq_len(s, len, "fs_read") ||
        str_eq_len(s, len, "fs_write") || str_eq_len(s, len, "sys_spawn") || str_eq_len(s, len, "drawRect") ||
        str_eq_len(s, len, "drawText") || str_eq_len(s, len, "swapBuffers")) return 1;
    return 0;
}

static void edit_get_lc(int pos, int* out_line, int* out_col) {
    int line = 0, col = 0;
    for (int i = 0; i < pos; i++) {
        if (edit_buf[i] == '\n') { line++; col = 0; }
        else col++;
    }
    *out_line = line; *out_col = col;
}

static int edit_find_pos(int target_line, int target_col) {
    int line = 0, i = 0;
    while (i < edit_len && line < target_line) { if (edit_buf[i] == '\n') line++; i++; }
    int col = 0;
    while (i < edit_len && edit_buf[i] != '\n' && col < target_col) { i++; col++; }
    return i;
}

static void edit_open(const char* resolved_path) {
    de_strcpy(edit_path, resolved_path, sizeof(edit_path));
    int r = fs_read(edit_path, edit_buf, EDIT_MAX_SZ);
    edit_len = (r > 0) ? r : 0;
    edit_buf[edit_len] = '\0';
    edit_cur = edit_len;
    edit_scroll = 0;
    edit_lshift = 0;
    edit_rshift = 0;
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

    if (sc == 0x01) { /* ESC */
        term_mode = 0;
        term_push("Edit cancelled.", DE_RGB(255, 255, 0));
        return;
    }
    if (sc == 0x1C) {
        if (edit_rshift) {
            int wres = fs_write(edit_path, edit_buf, (uint64_t)edit_len);
            term_mode = 0;
            term_push(wres == 0 ? "File saved successfully." : "Error saving file.",
                      wres == 0 ? DE_RGB(0, 255, 100) : DE_RGB(255, 80, 80));
            return;
        }
        if (edit_len < EDIT_MAX_SZ) {
            for (int k = edit_len; k > edit_cur; k--) edit_buf[k] = edit_buf[k - 1];
            edit_buf[edit_cur++] = '\n';
            edit_buf[++edit_len] = '\0';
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

static void edit_paint_sandbox(int32_t cx, int32_t cy, int32_t cw, int32_t ch) {
    int32_t vis_rows = (ch - 44) / 20;
    if (vis_rows < 1) vis_rows = 1;

    int cur_line = 0, cur_col = 0;
    edit_get_lc(edit_cur, &cur_line, &cur_col);
    if (cur_line < edit_scroll) edit_scroll = cur_line;
    if (cur_line >= edit_scroll + vis_rows) edit_scroll = cur_line - vis_rows + 1;

    de_gfx_fill_rect(cx, cy, cw, ch, DE_RGB(16, 18, 24));
    de_gfx_fill_rect(cx, cy, cw, 28, DE_RGB(28, 32, 42));
    de_gfx_draw_text("EDIT", cx + 10, cy + 19, DE_RGB(80, 210, 255));
    de_gfx_draw_text(edit_path, cx + 64, cy + 19, DE_RGB(235, 235, 240));

    char pos[32], n1[12], n2[12];
    de_itoa(cur_line + 1, n1); de_itoa(cur_col + 1, n2);
    de_strcpy(pos, "L:", 32); de_strcat(pos, n1, 32);
    de_strcat(pos, " C:", 32); de_strcat(pos, n2, 32);
    de_gfx_draw_text(pos, cx + cw - 330, cy + 19, DE_RGB(150, 240, 150));
    de_gfx_draw_text("RShift+Enter: Save | ESC: Exit", cx + cw - 235, cy + 19, DE_RGB(170, 180, 200));

    int line = 0, col = 0, px = cx + 10, i = 0;
    int32_t top_y = cy + 46;
    while (i < edit_len) {
        if (edit_buf[i] == '\n') {
            line++; col = 0; px = cx + 10; i++;
            if (line >= edit_scroll + vis_rows) break;
            continue;
        }
        bool vis = (line >= edit_scroll && line < edit_scroll + vis_rows);
        int32_t sy = top_y + (line - edit_scroll) * 20;

        if (edit_buf[i] == '/' && i + 1 < edit_len && edit_buf[i + 1] == '/') {
            int st = i; while (i < edit_len && edit_buf[i] != '\n') i++;
            if (vis) for (int k = st; k < i && px < cx + cw - 8; k++, col++) px += de_gfx_draw_char(edit_buf[k], px, sy, DE_RGB(120, 135, 150));
            continue;
        }
        if (edit_buf[i] == '#' && col == 0) {
            int st = i; while (i < edit_len && edit_buf[i] != '\n') i++;
            if (vis) for (int k = st; k < i && px < cx + cw - 8; k++, col++) px += de_gfx_draw_char(edit_buf[k], px, sy, DE_RGB(200, 130, 255));
            continue;
        }
        if (edit_buf[i] == '"' || edit_buf[i] == '\'') {
            char q = edit_buf[i]; int st = i++;
            while (i < edit_len && edit_buf[i] != '\n') {
                if (edit_buf[i] == '\\' && i + 1 < edit_len) { i += 2; continue; }
                if (edit_buf[i] == q) { i++; break; }
                i++;
            }
            if (vis) for (int k = st; k < i && px < cx + cw - 8; k++, col++) px += de_gfx_draw_char(edit_buf[k], px, sy, DE_RGB(255, 185, 95));
            continue;
        }
        if (is_digit_char(edit_buf[i])) {
            int st = i; while (i < edit_len && (is_ident_char(edit_buf[i]) || edit_buf[i] == '.')) i++;
            if (vis) for (int k = st; k < i && px < cx + cw - 8; k++, col++) px += de_gfx_draw_char(edit_buf[k], px, sy, DE_RGB(150, 240, 150));
            continue;
        }
        if (is_ident_start(edit_buf[i])) {
            int st = i; while (i < edit_len && is_ident_char(edit_buf[i])) i++;
            int tl = i - st;
            DeColor colc = DE_RGB(235, 235, 240);
            if (is_c_kw(&edit_buf[st], tl)) colc = DE_RGB(80, 210, 255);
            else if (is_c_api(&edit_buf[st], tl)) colc = DE_RGB(255, 225, 120);
            if (vis) for (int k = st; k < i && px < cx + cw - 8; k++, col++) px += de_gfx_draw_char(edit_buf[k], px, sy, colc);
            continue;
        }
        if (vis && px < cx + cw - 8) {
            px += de_gfx_draw_char(edit_buf[i], px, sy, DE_RGB(185, 205, 230));
            col++;
        }
        i++;
    }

    int32_t cur_sx = cx + 10;
    int ls = edit_find_pos(cur_line, 0);
    for (int k = ls; k < edit_cur && k < edit_len && edit_buf[k] != '\n'; k++) {
        cur_sx += de_gfx_char_advance(edit_buf[k]);
    }
    int32_t cur_sy = top_y + (cur_line - edit_scroll) * 20;
    de_gfx_fill_rect(cur_sx, cur_sy - 14, 2, 18, DE_RGB(0, 255, 255));
}

/* ==================== Оболочка sh ==================== */
static void term_exec(char* raw) {
    char echo_line[TERM_LINE_LEN];
    de_strcpy(echo_line, term_cwd, TERM_LINE_LEN);
    de_strcat(echo_line, "> ", TERM_LINE_LEN);
    de_strcat(echo_line, raw, TERM_LINE_LEN);
    term_push(echo_line, DE_RGB(100, 200, 255));

    char* argv[TERM_MAX_TOKS];
    int argc = tokenize(raw, argv, TERM_MAX_TOKS);
    if (argc == 0) return;

    if (de_strcmp(argv[0], "help") == 0) {
        term_push("Available commands:", DE_RGB(200, 200, 200));
        term_push("  ver, clear, reboot, shutdown, pwd, cd, ls, cat", DE_RGB(155, 165, 180));
        term_push("  touch, mkdir, rm, edit, cc, math, cores, ps", DE_RGB(155, 165, 180));
        term_push("  ./name [args] [&] - Run program", DE_RGB(155, 165, 180));
        return;
    }
    if (de_strcmp(argv[0], "ver") == 0) { term_push("Pillarix OS v4L-RC (User Space Shell)", DE_RGB(0, 255, 100)); return; }
    if (de_strcmp(argv[0], "clear") == 0) { term_count = 0; return; }
    if (de_strcmp(argv[0], "reboot") == 0) { sys_reboot(); return; }
    if (de_strcmp(argv[0], "shutdown") == 0) { sys_shutdown(); return; }
    if (de_strcmp(argv[0], "pwd") == 0) { term_push(term_cwd, DE_RGB(255, 255, 255)); return; }
    if (de_strcmp(argv[0], "cd") == 0) {
        char res[128]; resolve_path(argc > 1 ? argv[1] : "/", res, sizeof(res));
        if (!fs_is_dir(res)) term_push("cd: No such directory", DE_RGB(255, 80, 80));
        else de_strcpy(term_cwd, res, sizeof(term_cwd));
        return;
    }
    if (de_strcmp(argv[0], "ls") == 0) {
        static PxDirEntry entries[32];
        char res[128]; resolve_path(argc > 1 ? argv[1] : "", res, sizeof(res));
        int cnt = fs_list(res, entries, 32);
        if (cnt < 0) { term_push("ls: failed or not a directory", DE_RGB(255, 80, 80)); return; }
        for (int i = 0; i < cnt; i++) {
            if (de_strcmp(entries[i].name, ".") == 0) continue;
            char line[TERM_LINE_LEN]; de_strcpy(line, entries[i].name, TERM_LINE_LEN);
            if (entries[i].file_type == 2) de_strcat(line, "/", TERM_LINE_LEN);
            term_push(line, entries[i].file_type == 2 ? DE_RGB(100, 200, 255) : DE_RGB(255, 255, 255));
        }
        return;
    }
    if (de_strcmp(argv[0], "cat") == 0) {
        if (argc < 2) { term_push("Usage: cat <file>", DE_RGB(255, 80, 80)); return; }
        static char fbuf[1024];
        char res[128]; resolve_path(argv[1], res, sizeof(res));
        int n = fs_read(res, fbuf, sizeof(fbuf) - 1);
        if (n < 0) { term_push("cat: failed to read file", DE_RGB(255, 80, 80)); return; }
        if (n == 0) { term_push("cat: empty file", DE_RGB(255, 255, 0)); return; }
        char lbuf[TERM_LINE_LEN]; int lp = 0;
        for (int i = 0; i < n; i++) {
            if (fbuf[i] == '\n' || lp >= TERM_LINE_LEN - 2) {
                lbuf[lp] = '\0'; term_push(lbuf, DE_RGB(240, 240, 240)); lp = 0;
            } else if ((unsigned char)fbuf[i] >= 32) lbuf[lp++] = fbuf[i];
        }
        if (lp > 0) { lbuf[lp] = '\0'; term_push(lbuf, DE_RGB(240, 240, 240)); }
        return;
    }
    if (de_strcmp(argv[0], "touch") == 0) {
        if (argc < 2) { term_push("Usage: touch <file>", DE_RGB(255, 80, 80)); return; }
        char res[128]; resolve_path(argv[1], res, sizeof(res));
        term_push(fs_write(res, "", 0) == 0 ? "File created" : "touch: error",
                  fs_write(res, "", 0) == 0 ? DE_RGB(0, 255, 0) : DE_RGB(255, 80, 80));
        return;
    }
    if (de_strcmp(argv[0], "mkdir") == 0) {
        if (argc < 2) { term_push("Usage: mkdir <dir>", DE_RGB(255, 80, 80)); return; }
        char res[128]; resolve_path(argv[1], res, sizeof(res));
        term_push(fs_mkdir(res) == 0 ? "Directory created" : "mkdir: error", DE_RGB(0, 255, 0));
        return;
    }
    if (de_strcmp(argv[0], "rm") == 0) {
        if (argc < 2) { term_push("Usage: rm <path>", DE_RGB(255, 80, 80)); return; }
        char res[128]; resolve_path(argv[1], res, sizeof(res));
        int r = fs_remove(res);
        if (r == 0) term_push("Removed successfully", DE_RGB(0, 255, 0));
        else if (r == -21) term_push("rm: directory not empty", DE_RGB(255, 80, 80));
        else term_push("rm: failed to remove", DE_RGB(255, 80, 80));
        return;
    }
    if (de_strcmp(argv[0], "edit") == 0) {
        if (argc < 2) { term_push("Usage: edit <file>", DE_RGB(255, 80, 80)); return; }
        char res[128]; resolve_path(argv[1], res, sizeof(res));
        edit_open(res);
        return;
    }
    if (de_strcmp(argv[0], "cc") == 0) {
        if (argc < 2) { term_push("Usage: cc <source.c> [out]", DE_RGB(255, 80, 80)); return; }
        char args[256]; build_args(argv, 1, argc, args, sizeof(args));
        int tid = spawn_core("/apps/core/cc", "/cc.plx", "/cc", args);
        if (tid < 0) term_push("cc: not found", DE_RGB(255, 80, 80));
        else {
            uint64_t code = sys_wait(tid);
            term_push(code == 0 ? "cc: compiled OK" : "cc: error", code == 0 ? DE_RGB(0, 255, 100) : DE_RGB(255, 80, 80));
        }
        return;
    }
    if (de_strcmp(argv[0], "math") == 0) {
        if (argc < 2) { term_push("Usage: math <expr>", DE_RGB(255, 80, 80)); return; }
        char args[256]; build_args(argv, 1, argc, args, sizeof(args));
        int tid = spawn_core("/apps/core/math", "/math.plx", "/math", args);
        if (tid < 0) term_push("math: not found", DE_RGB(255, 80, 80));
        else sys_wait(tid);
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
            term_push(row, DE_RGB(100, 200, 255));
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
            term_push(row, DE_RGB(0, 255, 100));
        }
        return;
    }
    if (argv[0][0] == '.' && argv[0][1] == '/') {
        int bg = (argc > 1 && de_strcmp(argv[argc - 1], "&") == 0) ? 1 : 0;
        int arg_end = bg ? (argc - 1) : argc;
        char args[256]; args[0] = '\0';
        if (arg_end > 1) build_args(argv, 1, arg_end, args, sizeof(args));
        char res[128]; resolve_path(argv[0] + 2, res, sizeof(res));
        int tid = sys_spawn_args(res, args[0] ? args : 0);
        if (tid < 0) { term_push("./: failed to spawn program", DE_RGB(255, 80, 80)); return; }
        if (bg) { term_push("Started in background", DE_RGB(0, 255, 100)); return; }
        uint64_t code = sys_wait(tid);
        if (code != 0) {
            char hb[24], row[TERM_LINE_LEN]; u64_hex(code, hb);
            de_strcpy(row, "exit: ", TERM_LINE_LEN); de_strcat(row, hb, TERM_LINE_LEN);
            term_push(row, DE_RGB(255, 255, 0));
        }
        return;
    }

    term_push("Unknown command (type 'help')", DE_RGB(255, 80, 80));
}

void de_term_init(void) {
    if (term_ready) return;
    term_ready = true;
    term_mode = 0;
    term_count = 0;
    term_len = 0;
    term_cur = 0;
    term_cmd[0] = '\0';
    de_strcpy(term_cwd, "/", sizeof(term_cwd));
    term_push("Pillarix User-Space Shell ready.", DE_RGB(0, 255, 100));
}

void de_term_handle_scancode(int sc) {
    if (!term_ready) de_term_init();
    if (sc < 0) return;

    if (term_mode == 1) {
        edit_handle_sc(sc);
        return;
    }

    if (sc == 0x2A || sc == 0x36) { term_shift = 1; return; }
    if (sc == 0xAA || sc == 0xB6) { term_shift = 0; return; }
    if (sc & 0x80) return;

    if (sc == 0x4B) { if (term_cur > 0) term_cur--; }
    else if (sc == 0x4D) { if (term_cur < term_len) term_cur++; }
    else if (sc == 0x48) {
        if (term_hist_cnt > 0 && term_hist_idx > 0) {
            if (term_hist_idx == term_hist_cnt) { term_cmd[term_len] = '\0'; de_strcpy(term_draft, term_cmd, TERM_CMD_MAX); }
            term_hist_idx--;
            de_strcpy(term_cmd, term_hist[term_hist_idx], TERM_CMD_MAX);
            term_len = de_strlen(term_cmd);
            term_cur = term_len;
        }
    } else if (sc == 0x50) {
        if (term_hist_idx < term_hist_cnt) {
            term_hist_idx++;
            if (term_hist_idx == term_hist_cnt) de_strcpy(term_cmd, term_draft, TERM_CMD_MAX);
            else de_strcpy(term_cmd, term_hist[term_hist_idx], TERM_CMD_MAX);
            term_len = de_strlen(term_cmd);
            term_cur = term_len;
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
            term_cmd[term_len] = '\0';
            hist_add(term_cmd);
            term_draft[0] = '\0';
            term_exec(term_cmd);
        } else {
            char e[TERM_LINE_LEN]; de_strcpy(e, term_cwd, TERM_LINE_LEN); de_strcat(e, ">", TERM_LINE_LEN);
            term_push(e, DE_RGB(100, 200, 255));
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

void de_term_paint_direct(DeWindow* win, const DeTheme* theme,
                          int32_t cx, int32_t cy, int32_t cw, int32_t ch) {
    (void)win; (void)theme;
    if (!term_ready) de_term_init();

    if (term_mode == 1) {
        edit_paint_sandbox(cx, cy, cw, ch);
        return;
    }

    de_gfx_fill_rect(cx, cy, cw, ch, DE_RGB(0, 0, 0));

    int max_vis = (ch - 32) / 20;
    if (max_vis < 1) max_vis = 1;
    int start = (term_count > max_vis) ? (term_count - max_vis) : 0;

    int32_t y = cy + 20;
    for (int i = start; i < term_count; i++) {
        de_gfx_draw_text(term_lines[i], cx + 10, y, term_colors[i]);
        y += 20;
    }

    int32_t px = cx + 10;
    de_gfx_draw_text(term_cwd, px, y, DE_RGB(100, 200, 255));
    px += (int32_t)de_gfx_measure_text(term_cwd);
    px += de_gfx_draw_char('>', px, y, DE_RGB(255, 255, 255)) + 4;

    int32_t cur_x = px;
    for (int i = 0; i < term_len; i++) {
        if (i == term_cur) cur_x = px;
        px += de_gfx_draw_char(term_cmd[i], px, y, DE_RGB(255, 255, 255));
    }
    if (term_cur >= term_len) cur_x = px;
    de_gfx_draw_char('_', cur_x, y, DE_RGB(0, 255, 255));
}
