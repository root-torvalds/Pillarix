#include "gfx.h"

#define LINE_HEIGHT    20
#define CHAR_W         10
#define EDIT_TOP_Y     46
#define EDIT_VIS_ROWS  49
#define EDIT_MAX_COLS  186
#define EDIT_MAX       65536

static char edit_buf[EDIT_MAX + 1];

static int str_len(const char* s) {
    int n = 0;
    while (s[n] != '\0') n++;
    return n;
}

static int str_eq_len(const char* s, int len, const char* lit) {
    int i = 0;
    while (i < len && lit[i] != '\0') {
        if (s[i] != lit[i]) return 0;
        i++;
    }
    return i == len && lit[i] == '\0';
}

static void int_to_str(int64_t v, char* out) {
    char tmp[24];
    int t = 0, n = 0;
    if (v == 0) { out[0] = '0'; out[1] = '\0'; return; }
    if (v < 0) { out[n++] = '-'; v = -v; }
    while (v > 0) { tmp[t++] = '0' + (int)(v % 10); v /= 10; }
    while (t > 0) out[n++] = tmp[--t];
    out[n] = '\0';
}

static int is_ident_start(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static int is_ident_char(char c) {
    return is_ident_start(c) || (c >= '0' && c <= '9');
}

static int is_digit_char(char c) {
    return (c >= '0' && c <= '9');
}

/* Проверка ключевых слов без массива указателей (без релокаций в PLX0) */
static int is_c_keyword(const char* s, int len) {
    if (str_eq_len(s, len, "int")) return 1;
    if (str_eq_len(s, len, "char")) return 1;
    if (str_eq_len(s, len, "void")) return 1;
    if (str_eq_len(s, len, "short")) return 1;
    if (str_eq_len(s, len, "long")) return 1;
    if (str_eq_len(s, len, "unsigned")) return 1;
    if (str_eq_len(s, len, "signed")) return 1;
    if (str_eq_len(s, len, "uint8_t")) return 1;
    if (str_eq_len(s, len, "uint16_t")) return 1;
    if (str_eq_len(s, len, "uint32_t")) return 1;
    if (str_eq_len(s, len, "uint64_t")) return 1;
    if (str_eq_len(s, len, "int8_t")) return 1;
    if (str_eq_len(s, len, "int16_t")) return 1;
    if (str_eq_len(s, len, "int32_t")) return 1;
    if (str_eq_len(s, len, "int64_t")) return 1;
    if (str_eq_len(s, len, "size_t")) return 1;
    if (str_eq_len(s, len, "bool")) return 1;
    if (str_eq_len(s, len, "if")) return 1;
    if (str_eq_len(s, len, "else")) return 1;
    if (str_eq_len(s, len, "while")) return 1;
    if (str_eq_len(s, len, "for")) return 1;
    if (str_eq_len(s, len, "do")) return 1;
    if (str_eq_len(s, len, "switch")) return 1;
    if (str_eq_len(s, len, "case")) return 1;
    if (str_eq_len(s, len, "default")) return 1;
    if (str_eq_len(s, len, "return")) return 1;
    if (str_eq_len(s, len, "break")) return 1;
    if (str_eq_len(s, len, "continue")) return 1;
    if (str_eq_len(s, len, "goto")) return 1;
    if (str_eq_len(s, len, "struct")) return 1;
    if (str_eq_len(s, len, "union")) return 1;
    if (str_eq_len(s, len, "enum")) return 1;
    if (str_eq_len(s, len, "typedef")) return 1;
    if (str_eq_len(s, len, "sizeof")) return 1;
    if (str_eq_len(s, len, "static")) return 1;
    if (str_eq_len(s, len, "const")) return 1;
    if (str_eq_len(s, len, "inline")) return 1;
    if (str_eq_len(s, len, "extern")) return 1;
    if (str_eq_len(s, len, "volatile")) return 1;
    if (str_eq_len(s, len, "true")) return 1;
    if (str_eq_len(s, len, "false")) return 1;
    if (str_eq_len(s, len, "NULL")) return 1;
    return 0;
}

static int is_c_type_or_api(const char* s, int len) {
    if (str_eq_len(s, len, "main")) return 1;
    if (str_eq_len(s, len, "printf")) return 1;
    if (str_eq_len(s, len, "sys_write")) return 1;
    if (str_eq_len(s, len, "sys_exit")) return 1;
    if (str_eq_len(s, len, "sys_clear")) return 1;
    if (str_eq_len(s, len, "sys_getkey")) return 1;
    if (str_eq_len(s, len, "get_scancode")) return 1;
    if (str_eq_len(s, len, "sys_yield")) return 1;
    if (str_eq_len(s, len, "sys_get_ticks")) return 1;
    if (str_eq_len(s, len, "fs_read")) return 1;
    if (str_eq_len(s, len, "fs_write")) return 1;
    if (str_eq_len(s, len, "fs_mkdir")) return 1;
    if (str_eq_len(s, len, "fs_list")) return 1;
    if (str_eq_len(s, len, "fs_remove")) return 1;
    if (str_eq_len(s, len, "sys_spawn")) return 1;
    if (str_eq_len(s, len, "sys_spawn_args")) return 1;
    if (str_eq_len(s, len, "sys_wait")) return 1;
    if (str_eq_len(s, len, "drawRect")) return 1;
    if (str_eq_len(s, len, "drawText")) return 1;
    if (str_eq_len(s, len, "drawLine")) return 1;
    if (str_eq_len(s, len, "fillScreen")) return 1;
    if (str_eq_len(s, len, "swapBuffers")) return 1;
    if (str_eq_len(s, len, "get_mouse")) return 1;
    if (str_eq_len(s, len, "syscall3")) return 1;
    if (str_eq_len(s, len, "PxMouse")) return 1;
    if (str_eq_len(s, len, "PxDirEntry")) return 1;
    return 0;
}

static void get_cursor_lc(const char* buf, int pos, int* out_line, int* out_col) {
    int line = 0, col = 0;
    for (int i = 0; i < pos; i++) {
        if (buf[i] == '\n') { line++; col = 0; }
        else col++;
    }
    *out_line = line;
    *out_col = col;
}

static int find_pos_from_lc(const char* buf, int len, int target_line, int target_col) {
    int line = 0, i = 0;
    while (i < len && line < target_line) {
        if (buf[i] == '\n') line++;
        i++;
    }
    int col = 0;
    while (i < len && buf[i] != '\n' && col < target_col) {
        i++;
        col++;
    }
    return i;
}

static const char kbd_make_normal[256] = {
    [0x02] = '1',  [0x03] = '2',  [0x04] = '3',  [0x05] = '4',  [0x06] = '5',
    [0x07] = '6',  [0x08] = '7',  [0x09] = '8',  [0x0A] = '9',  [0x0B] = '0',
    [0x0C] = '-',  [0x0D] = '=',  [0x29] = '`',  [0x1A] = '[',  [0x1B] = ']',
    [0x27] = ';',  [0x28] = '\'', [0x33] = ',',  [0x34] = '.',  [0x35] = '/',
    [0x2B] = '\\', [0x1E] = 'a',  [0x30] = 'b',  [0x2E] = 'c',  [0x20] = 'd',
    [0x12] = 'e',  [0x21] = 'f',  [0x22] = 'g',  [0x23] = 'h',  [0x17] = 'i',
    [0x24] = 'j',  [0x25] = 'k',  [0x26] = 'l',  [0x32] = 'm',  [0x31] = 'n',
    [0x18] = 'o',  [0x19] = 'p',  [0x10] = 'q',  [0x13] = 'r',  [0x1F] = 's',
    [0x14] = 't',  [0x16] = 'u',  [0x2F] = 'v',  [0x11] = 'w',  [0x2D] = 'x',
    [0x15] = 'y',  [0x2C] = 'z'
};

static const char kbd_make_shift[256] = {
    [0x02] = '!',  [0x03] = '@',  [0x04] = '#',  [0x05] = '$',  [0x06] = '%',
    [0x07] = '^',  [0x08] = '&',  [0x09] = '*',  [0x0A] = '(',  [0x0B] = ')',
    [0x0C] = '_',  [0x0D] = '+',  [0x29] = '~',  [0x1A] = '{',  [0x1B] = '}',
    [0x27] = ':',  [0x28] = '\"', [0x33] = '<',  [0x34] = '>',  [0x35] = '?',
    [0x2B] = '|',  [0x1E] = 'A',  [0x30] = 'B',  [0x2E] = 'C',  [0x20] = 'D',
    [0x12] = 'E',  [0x21] = 'F',  [0x22] = 'G',  [0x23] = 'H',  [0x17] = 'I',
    [0x24] = 'J',  [0x25] = 'K',  [0x26] = 'L',  [0x32] = 'M',  [0x31] = 'N',
    [0x18] = 'O',  [0x19] = 'P',  [0x10] = 'Q',  [0x13] = 'R',  [0x1F] = 'S',
    [0x14] = 'T',  [0x16] = 'U',  [0x2F] = 'V',  [0x11] = 'W',  [0x2D] = 'X',
    [0x15] = 'Y',  [0x2C] = 'Z'
};

int main(int argc, char** argv) {
    if (argc < 2) {
        printf("Usage: edit <file>\n");
        return 1;
    }

    const char* path = argv[1];
    gfx_init();

    int len = 0;
    int r = fs_read(path, edit_buf, EDIT_MAX);
    if (r > 0) len = r;
    edit_buf[len] = '\0';

    int cur = len;
    int scroll_line = 0;
    int lshift = 0, rshift = 0;

    for (;;) {
        int cur_line = 0, cur_col = 0;
        get_cursor_lc(edit_buf, cur, &cur_line, &cur_col);
        if (cur_line < scroll_line) scroll_line = cur_line;
        if (cur_line >= scroll_line + EDIT_VIS_ROWS) scroll_line = cur_line - EDIT_VIS_ROWS + 1;

        fillScreen(16, 18, 24, 255);
        drawRect(0, 0, 1920, 30, 28, 32, 42, 255);
        drawText("EDIT", 12, 21, 80, 210, 255, 255);
        drawText(path, 70, 21, 235, 235, 240, 255);

        char pos_info[48];
        char n1[16], n2[16];
        int_to_str(cur_line + 1, n1);
        int_to_str(cur_col + 1, n2);
        int pi = 0;
        pos_info[pi++] = 'L'; pos_info[pi++] = ':';
        for (int k = 0; n1[k]; k++) pos_info[pi++] = n1[k];
        pos_info[pi++] = ' '; pos_info[pi++] = 'C'; pos_info[pi++] = ':';
        for (int k = 0; n2[k]; k++) pos_info[pi++] = n2[k];
        pos_info[pi] = '\0';
        drawText(pos_info, 700, 21, 150, 240, 150, 255);
        drawText("RShift+Enter: Save & Exit | ESC: Cancel", 1020, 21, 170, 180, 200, 255);

        int line = 0;
        int col = 0;
        int px = 12;
        int in_block_comment = 0;
        int i = 0;

        while (i < len) {
            if (edit_buf[i] == '\n') {
                line++;
                col = 0;
                px = 12;
                i++;
                if (line >= scroll_line + EDIT_VIS_ROWS) break;
                continue;
            }

            int visible = (line >= scroll_line && line < scroll_line + EDIT_VIS_ROWS);
            int sy = EDIT_TOP_Y + (line - scroll_line) * LINE_HEIGHT;

            if (in_block_comment) {
                int start = i;
                while (i < len && edit_buf[i] != '\n') {
                    if (edit_buf[i] == '*' && i + 1 < len && edit_buf[i + 1] == '/') {
                        i += 2;
                        in_block_comment = 0;
                        break;
                    }
                    i++;
                }
                if (visible) {
                    for (int k = start; k < i && px < 1908; k++, col++) {
                        drawChar(edit_buf[k], px, sy, 120, 135, 150, 255);
                        px += get_glyph_metrics(edit_buf[k]).advance_x;
                    }
                }
                continue;
            }

            if (edit_buf[i] == '/' && i + 1 < len && edit_buf[i + 1] == '*') {
                in_block_comment = 1;
                int start = i;
                i += 2;
                while (i < len && edit_buf[i] != '\n') {
                    if (edit_buf[i] == '*' && i + 1 < len && edit_buf[i + 1] == '/') {
                        i += 2;
                        in_block_comment = 0;
                        break;
                    }
                    i++;
                }
                if (visible) {
                    for (int k = start; k < i && px < 1908; k++, col++) {
                        drawChar(edit_buf[k], px, sy, 120, 135, 150, 255);
                        px += get_glyph_metrics(edit_buf[k]).advance_x;
                    }
                }
                continue;
            }

            if (edit_buf[i] == '/' && i + 1 < len && edit_buf[i + 1] == '/') {
                int start = i;
                while (i < len && edit_buf[i] != '\n') i++;
                if (visible) {
                    for (int k = start; k < i && px < 1908; k++, col++) {
                        drawChar(edit_buf[k], px, sy, 120, 135, 150, 255);
                        px += get_glyph_metrics(edit_buf[k]).advance_x;
                    }
                }
                continue;
            }

            if (edit_buf[i] == '#' && col == 0) {
                int start = i;
                while (i < len && edit_buf[i] != '\n') i++;
                if (visible) {
                    for (int k = start; k < i && px < 1908; k++, col++) {
                        drawChar(edit_buf[k], px, sy, 200, 130, 255, 255);
                        px += get_glyph_metrics(edit_buf[k]).advance_x;
                    }
                }
                continue;
            }

            if (edit_buf[i] == '"' || edit_buf[i] == '\'') {
                char q = edit_buf[i];
                int start = i++;
                while (i < len && edit_buf[i] != '\n') {
                    if (edit_buf[i] == '\\' && i + 1 < len) { i += 2; continue; }
                    if (edit_buf[i] == q) { i++; break; }
                    i++;
                }
                if (visible) {
                    for (int k = start; k < i && px < 1908; k++, col++) {
                        drawChar(edit_buf[k], px, sy, 255, 185, 95, 255);
                        px += get_glyph_metrics(edit_buf[k]).advance_x;
                    }
                }
                continue;
            }

            if (is_digit_char(edit_buf[i])) {
                int start = i;
                while (i < len && (is_ident_char(edit_buf[i]) || edit_buf[i] == '.')) i++;
                if (visible) {
                    for (int k = start; k < i && px < 1908; k++, col++) {
                        drawChar(edit_buf[k], px, sy, 150, 240, 150, 255);
                        px += get_glyph_metrics(edit_buf[k]).advance_x;
                    }
                }
                continue;
            }

            if (is_ident_start(edit_buf[i])) {
                int start = i;
                while (i < len && is_ident_char(edit_buf[i])) i++;
                int tok_len = i - start;
                uint8_t cr = 235, cg = 235, cb = 240;
                if (is_c_keyword(&edit_buf[start], tok_len)) {
                    cr = 80; cg = 210; cb = 255;
                } else if (is_c_type_or_api(&edit_buf[start], tok_len)) {
                    cr = 255; cg = 225; cb = 120;
                }
                if (visible) {
                    for (int k = start; k < i && px < 1908; k++, col++) {
                        drawChar(edit_buf[k], px, sy, cr, cg, cb, 255);
                        px += get_glyph_metrics(edit_buf[k]).advance_x;
                    }
                }
                continue;
            }

            if (visible && px < 1908) {
                char c = edit_buf[i];
                uint8_t cr = 170, cg = 200, cb = 230;
                if (c == ' ' || c == '\t') { cr = 235; cg = 235; cb = 240; }
                drawChar(c, px, sy, cr, cg, cb, 255);
                px += get_glyph_metrics(c).advance_x;
                col++;
            }
            i++;
        }

        int cur_sx = 12;
        int line_start = find_pos_from_lc(edit_buf, len, cur_line, 0);
        for (int k = line_start; k < cur && k < len && edit_buf[k] != '\n'; k++) {
            cur_sx += get_glyph_metrics(edit_buf[k]).advance_x;
        }
        if (cur_sx > 1916) cur_sx = 1916;
        int cur_sy = EDIT_TOP_Y + (cur_line - scroll_line) * LINE_HEIGHT;
        drawRect(cur_sx, cur_sy - 14, 2, 18, 0, 255, 255, 255);
        swapBuffers();

        int sc = get_scancode(1);
        if (sc == 0x2A) { lshift = 1; continue; }
        if (sc == 0xAA) { lshift = 0; continue; }
        if (sc == 0x36) { rshift = 1; continue; }
        if (sc == 0xB6) { rshift = 0; continue; }

        if (sc == 0x01) { /* ESC */
            return 2;
        }
        if (sc == 0x1C) {
            if (rshift) {
                int wres = fs_write(path, edit_buf, (uint64_t)len);
                return (wres == 0) ? 0 : 1;
            } else if (len < EDIT_MAX) {
                for (int k = len; k > cur; k--) edit_buf[k] = edit_buf[k - 1];
                edit_buf[cur++] = '\n';
                edit_buf[++len] = '\0';
            }
        } else if (sc == 0x0E) {
            if (cur > 0) {
                for (int k = cur - 1; k < len - 1; k++) edit_buf[k] = edit_buf[k + 1];
                len--; cur--;
                edit_buf[len] = '\0';
            }
        } else if (sc == 0x53) {
            if (cur < len) {
                for (int k = cur; k < len - 1; k++) edit_buf[k] = edit_buf[k + 1];
                len--;
                edit_buf[len] = '\0';
            }
        } else if (sc == 0x4B) {
            if (cur > 0) cur--;
        } else if (sc == 0x4D) {
            if (cur < len) cur++;
        } else if (sc == 0x48) {
            if (cur_line > 0) cur = find_pos_from_lc(edit_buf, len, cur_line - 1, cur_col);
        } else if (sc == 0x50) {
            cur = find_pos_from_lc(edit_buf, len, cur_line + 1, cur_col);
        } else if (sc == 0x47) {
            cur = find_pos_from_lc(edit_buf, len, cur_line, 0);
        } else if (sc == 0x4F) {
            cur = find_pos_from_lc(edit_buf, len, cur_line, 100000);
        } else if (sc == 0x0F) {
            for (int t = 0; t < 4 && len < EDIT_MAX; t++) {
                for (int k = len; k > cur; k--) edit_buf[k] = edit_buf[k - 1];
                edit_buf[cur++] = ' ';
                edit_buf[++len] = '\0';
            }
        } else if (sc < 128) {
            char c = (sc == 0x39) ? ' ' : ((lshift || rshift) ? kbd_make_shift[sc] : kbd_make_normal[sc]);
            if (c != 0 && len < EDIT_MAX) {
                for (int k = len; k > cur; k--) edit_buf[k] = edit_buf[k - 1];
                edit_buf[cur++] = c;
                edit_buf[++len] = '\0';
            }
        }
    }
    return 0;
}
