#ifdef HOST_TEST
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#else
#include "px.h"
#endif

/* =========================================================================
 * Pillarix C Compiler (cc.c) -> PLX0 x86-64
 * Поддерживает #include ("px.h", "gfx.h", "wm.h" и файлы с диска),
 * #define (в т.ч. с аргументами и __VA_ARGS__), #ifdef/#ifndef/#else/#endif,
 * struct/typedef/enum, указатели на функции, тернарный ?:, выражения C.
 * ========================================================================= */

#define SRC_MAX     40960
#define OUT_MAX     81920
#define DATA_MAX    32768
#define TOK_MAX     10240
#define SYM_MAX     512
#define FIX_MAX     2048
#define DEF_MAX     256
#define STRUCT_MAX  32
#define FIELD_MAX   20
#define ENUM_MAX    256
#define LOOP_MAX    32
#define INC_MAX     32

enum {
    TY_VOID = 0,
    TY_CHAR,
    TY_SHORT,
    TY_INT,
    TY_LONG,
    TY_STRUCT
};

typedef struct {
    int base;       /* TY_* */
    int ptr;        /* глубина указателя (1 = *, 2 = **, ...) */
    int is_unsigned;
    int arr_len;    /* > 0 если массив */
    int struct_id;  /* индекс в structs[] если TY_STRUCT */
    int is_fn_ptr;  /* 1 если указатель на функцию */
} Type;

typedef struct {
    char name[48];
    Type type;
    int offset;
} Field;

typedef struct {
    char name[48];
    int size;
    int align;
    int packed;
    int nfields;
    Field fields[FIELD_MAX];
} StructDef;

typedef struct {
    char name[48];
    Type type;
} Typedef;

typedef struct {
    char name[48];
    int64_t val;
} EnumConst;

enum {
    TK_EOF = 0,
    TK_NUM,
    TK_STR,
    TK_IDENT,
    TK_VOID = 256, TK_CHAR, TK_SHORT, TK_INT, TK_LONG,
    TK_UNSIGNED, TK_SIGNED, TK_STATIC, TK_CONST, TK_INLINE, TK_VOLATILE, TK_EXTERN,
    TK_STRUCT, TK_UNION, TK_ENUM, TK_TYPEDEF,
    TK_IF, TK_ELSE, TK_WHILE, TK_FOR, TK_DO, TK_SWITCH, TK_CASE, TK_DEFAULT,
    TK_RETURN, TK_BREAK, TK_CONTINUE, TK_SIZEOF, TK_ASM,
    TK_EQ, TK_NE, TK_LE, TK_GE, TK_AND, TK_OR, TK_SHL, TK_SHR,
    TK_INC, TK_DEC, TK_ADDEQ, TK_SUBEQ, TK_MULEQ, TK_DIVEQ, TK_ARROW
};

typedef struct {
    int64_t val;
    int pos;
    uint16_t kind;
    uint16_t len;
    uint32_t line;
} Token;

enum { SYM_LOCAL = 1, SYM_GLOBAL = 2, SYM_FUNC = 3, SYM_BUILTIN = 4 };

typedef struct {
    char name[48];
    int kind;
    Type type;
    int offset;
    int defined;
} Sym;

typedef struct {
    char name[48];
    int has_args;
    int nargs;
    int is_variadic;
    char args[8][32];
    char body[256];
} Macro;

enum { FIX_CALL = 1, FIX_DATA = 2 };

typedef struct {
    int kind;
    int code_off;
    int target;
} Fixup;

/* Глобальные буферы */
static char pp_buf[SRC_MAX];
static int pp_len = 0;
static char text_pool[SRC_MAX];
static int text_pool_len = 0;

static Token toks[TOK_MAX];
static int ntoks = 0;
static int tidx = 0;

static uint8_t code[OUT_MAX];
static int code_len = 0;

static uint8_t data_sec[DATA_MAX];
static int data_len = 0;

static Sym syms[SYM_MAX];
static int nsyms = 0;

static StructDef structs[STRUCT_MAX];
static int nstructs = 0;

static Typedef typedefs[128];
static int ntypedefs = 0;

static EnumConst enums[ENUM_MAX];
static int nenums = 0;

static Macro macros[DEF_MAX];
static int nmacros = 0;

static char included_files[INC_MAX][64];
static int nincluded = 0;

static Fixup fixes[FIX_MAX];
static int nfixes = 0;

static int stack_off = 0;
static int func_ret_patch[64];
static int func_ret_cnt = 0;
static Type cur_func_ret_type;

static int loop_brk[LOOP_MAX][32];
static int loop_brk_cnt[LOOP_MAX];
static int loop_cont_target[LOOP_MAX];
static int loop_depth = 0;

static int had_error = 0;

/* ---------------- Утилиты ---------------- */
static int c_strlen(const char* s) { int n = 0; while (s[n]) n++; return n; }
static int c_strcmp(const char* a, const char* b) {
    int i = 0;
    while (a[i] && b[i]) {
        if (a[i] != b[i]) return (unsigned char)a[i] - (unsigned char)b[i];
        i++;
    }
    return (unsigned char)a[i] - (unsigned char)b[i];
}
static void c_strcpy(char* d, const char* s, int max) {
    int i = 0;
    while (s[i] && i < max - 1) { d[i] = s[i]; i++; }
    d[i] = '\0';
}
static void c_int_to_str(int64_t v, char* out) {
    char tmp[24]; int t = 0, n = 0;
    if (v == 0) { out[0] = '0'; out[1] = '\0'; return; }
    if (v < 0) { out[n++] = '-'; v = -v; }
    while (v > 0) { tmp[t++] = '0' + (int)(v % 10); v /= 10; }
    while (t > 0) out[n++] = tmp[--t];
    out[n] = '\0';
}
static void out_str(const char* s) {
#ifdef HOST_TEST
    fputs(s, stdout);
#else
    printf(s);
#endif
}
static void tok_name(const Token* t, char* out, int max);
static void compile_error(int line, const char* msg) {
    if (had_error) return;
    had_error = 1;
    char lbuf[16], t1[16], t2[16], pbuf[48];
    c_int_to_str(line, lbuf);
    c_int_to_str(tidx, t1);
    c_int_to_str(ntoks, t2);
    out_str("cc error (line ");
    out_str(lbuf);
    out_str("): ");
    out_str(msg);
    out_str(" [");
    out_str(t1);
    out_str("/");
    out_str(t2);
    if (tidx > 0) {
        tok_name(&toks[tidx - 1], pbuf, sizeof(pbuf));
        out_str(" after '");
        out_str(pbuf);
        out_str("'");
    }
    out_str("]\n");
}

/* ---------------- Встроенные заголовки Pillarix OS ---------------- */
static const char builtin_px_h[] =
"#pragma once\n"
"typedef unsigned char uint8_t;\n"
"typedef unsigned short uint16_t;\n"
"typedef unsigned int uint32_t;\n"
"typedef unsigned long uint64_t;\n"
"typedef signed char int8_t;\n"
"typedef short int16_t;\n"
"typedef int int32_t;\n"
"typedef long int64_t;\n"
"typedef unsigned long size_t;\n"
"typedef unsigned char bool;\n"
"#define true 1\n"
"#define false 0\n"
"#define NULL 0\n"
"#define MOUSE_LEFT 1\n"
"#define MOUSE_RIGHT 2\n"
"#define MOUSE_MIDDLE 4\n"
"#define QT_ABSOLUTE_SIZE 0\n"
"#define QT_RELATIVE_SIZE 1\n"
"typedef struct __attribute__((packed)) { uint32_t a, b, c, d; uint8_t r, g, bl, al; } PxGfxArgs;\n"
"typedef struct __attribute__((packed)) { uint32_t x; uint32_t y; uint32_t buttons; } PxMouse;\n"
"typedef struct __attribute__((packed)) { uint64_t text; uint32_t x, y; uint8_t r, g, b, a; } PxTextArgs;\n"
"typedef struct __attribute__((packed)) { uint32_t x, y, w, h; uint32_t xRadius, yRadius, mode; uint8_t r, g, b, a; } PxRoundRectArgs;\n"
"typedef struct __attribute__((packed)) { uint32_t x, y, w, h; int32_t startAngle, spanAngle; uint8_t r, g, b, a; } PxArcArgs;\n"
"typedef struct __attribute__((packed)) { char name[256]; uint8_t file_type; } PxDirEntry;\n"
"typedef struct __attribute__((packed)) { uint32_t cpu_id; uint32_t task_count; uint64_t ticks; } PxCpuInfo;\n"
"typedef struct { int id; int cpu_id; int is_user; int state; uint64_t rsp, kstack_top, user_mem_base, user_mem_size, exit_code, ticks_used; char name[32]; } PxTaskInfo;\n"
"static inline int64_t syscall3(uint64_t n, uint64_t a1, uint64_t a2, uint64_t a3) { __asm__ volatile(\"syscall3\"); }\n"
"static inline void sys_exit(int code) { syscall3(0, (uint64_t)code, 0, 0); }\n"
"static inline void sys_write(const char* s, uint64_t len) { syscall3(1, (uint64_t)s, len, 0); }\n"
"static inline char sys_getkey(void) { return (char)syscall3(2, 0, 0, 0); }\n"
"static inline void sys_clear(void) { syscall3(3, 0, 0, 0); }\n"
"static inline uint32_t get_mouse(PxMouse* m) { return (uint32_t)syscall3(7, (uint64_t)m, 0, 0); }\n"
"static inline uint32_t wait_click(PxMouse* m) { return (uint32_t)syscall3(7, (uint64_t)m, 1, 0); }\n"
"static inline uint32_t wait_mouse(PxMouse* m) { return (uint32_t)syscall3(7, (uint64_t)m, 2, 0); }\n"
"static inline void printf(const char* s) { uint64_t n = 0; while (s[n]) n++; sys_write(s, n); }\n"
"static inline void sys_yield(void) { syscall3(17, 0, 0, 0); }\n"
"static inline uint64_t sys_get_ticks(void) { return (uint64_t)syscall3(18, 0, 0, 0); }\n"
"static inline int get_scancode(int blocking) { return (int)syscall3(19, (uint64_t)blocking, 0, 0); }\n"
"static inline int fs_read(const char* p, void* b, uint64_t max) { return (int)syscall3(20, (uint64_t)p, (uint64_t)b, max); }\n"
"static inline int fs_write(const char* p, const void* b, uint64_t sz) { return (int)syscall3(21, (uint64_t)p, (uint64_t)b, sz); }\n"
"static inline int fs_mkdir(const char* p) { return (int)syscall3(22, (uint64_t)p, 0, 0); }\n"
"static inline int fs_is_dir(const char* p) { return (int)syscall3(23, (uint64_t)p, 0, 0); }\n"
"static inline int fs_list(const char* p, PxDirEntry* out, uint64_t max) { return (int)syscall3(24, (uint64_t)p, (uint64_t)out, max); }\n"
"static inline void fs_mkfs(void) { syscall3(25, 0, 0, 0); }\n"
"static inline int sys_spawn(const char* p) { return (int)syscall3(26, (uint64_t)p, 0, 0); }\n"
"static inline int sys_spawn_args(const char* p, const char* args) { return (int)syscall3(26, (uint64_t)p, (uint64_t)args, 0); }\n"
"static inline uint64_t sys_wait(int tid) { return (uint64_t)syscall3(27, (uint64_t)tid, 0, 0); }\n"
"static inline int sys_ps(PxTaskInfo* out, uint64_t max) { return (int)syscall3(28, (uint64_t)out, max, 0); }\n"
"static inline int sys_cores(PxCpuInfo* out, uint64_t max) { return (int)syscall3(29, (uint64_t)out, max, 0); }\n"
"static inline void sys_reboot(void) { syscall3(30, 0, 0, 0); }\n"
"static inline void sys_shutdown(void) { syscall3(31, 0, 0, 0); }\n"
"static inline int fs_remove(const char* p) { return (int)syscall3(32, (uint64_t)p, 0, 0); }\n"
"static inline uint32_t* sys_map_fb(void) { return (uint32_t*)syscall3(33, 0, 0, 0); }\n"
"static inline void sys_fb_flush(void) { syscall3(34, 0, 0, 0); }\n"
"static inline int sys_shm_alloc(uint64_t size) { return (int)syscall3(35, size, 0, 0); }\n"
"static inline void* sys_shm_map(int id) { return (void*)syscall3(36, (uint64_t)id, 0, 0); }\n"
"static inline void sys_out_begin(int x, int y) { syscall3(37, (uint64_t)x, (uint64_t)y, 0); }\n"
"#ifndef PX_USER_GFX\n"
"static inline void drawRect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint8_t r, uint8_t g, uint8_t b, uint8_t a) { PxGfxArgs args = { x, y, w, h, r, g, b, a }; syscall3(4, (uint64_t)&args, 0, 0); }\n"
"static inline void drawPoint(uint32_t x, uint32_t y, uint8_t r, uint8_t g, uint8_t b, uint8_t a) { drawRect(x, y, 1, 1, r, g, b, a); }\n"
"static inline void drawLine(uint32_t x1, uint32_t y1, uint32_t x2, uint32_t y2, uint8_t r, uint8_t g, uint8_t b, uint8_t a) { PxGfxArgs args = { x1, y1, x2, y2, r, g, b, a }; syscall3(5, (uint64_t)&args, 0, 0); }\n"
"static inline void fillScreen(uint8_t r, uint8_t g, uint8_t b, uint8_t a) { drawRect(0, 0, 1920, 1080, r, g, b, a); }\n"
"static inline void drawText(const char* text, uint32_t x, uint32_t y, uint8_t r, uint8_t g, uint8_t b, uint8_t a) { PxTextArgs args = { (uint64_t)text, x, y, r, g, b, a }; syscall3(8, (uint64_t)&args, 0, 0); }\n"
"static inline void drawEllipse(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint8_t r, uint8_t g, uint8_t b, uint8_t a) { PxGfxArgs args = { x, y, w, h, r, g, b, a }; syscall3(9, (uint64_t)&args, 0, 0); }\n"
"static inline uint32_t measureText(const char* text) { return (uint32_t)syscall3(10, (uint64_t)text, 0, 0); }\n"
"static inline void swapBuffers(void) { syscall3(6, 0, 0, 0); }\n"
"static inline void drawRoundedRect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t xRadius, uint32_t yRadius, uint32_t mode, uint8_t r, uint8_t g, uint8_t b, uint8_t a) { PxRoundRectArgs args = { x, y, w, h, xRadius, yRadius, mode, r, g, b, a }; syscall3(11, (uint64_t)&args, 0, 0); }\n"
"static inline void drawArc(uint32_t x, uint32_t y, uint32_t w, uint32_t h, int32_t startAngle, int32_t spanAngle, uint8_t r, uint8_t g, uint8_t b, uint8_t a) { PxArcArgs args = { x, y, w, h, startAngle, spanAngle, r, g, b, a }; syscall3(12, (uint64_t)&args, 0, 0); }\n"
"static inline void drawPie(uint32_t x, uint32_t y, uint32_t w, uint32_t h, int32_t startAngle, int32_t spanAngle, uint8_t r, uint8_t g, uint8_t b, uint8_t a) { PxArcArgs args = { x, y, w, h, startAngle, spanAngle, r, g, b, a }; syscall3(13, (uint64_t)&args, 0, 0); }\n"
"static inline void drawChord(uint32_t x, uint32_t y, uint32_t w, uint32_t h, int32_t startAngle, int32_t spanAngle, uint8_t r, uint8_t g, uint8_t b, uint8_t a) { PxArcArgs args = { x, y, w, h, startAngle, spanAngle, r, g, b, a }; syscall3(14, (uint64_t)&args, 0, 0); }\n"
"static inline void fillEllipse(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint8_t r, uint8_t g, uint8_t b, uint8_t a) { PxGfxArgs args = { x, y, w, h, r, g, b, a }; syscall3(15, (uint64_t)&args, 0, 0); }\n"
"static inline void fillRoundedRect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t xRadius, uint32_t yRadius, uint32_t mode, uint8_t r, uint8_t g, uint8_t b, uint8_t a) { PxRoundRectArgs args = { x, y, w, h, xRadius, yRadius, mode, r, g, b, a }; syscall3(16, (uint64_t)&args, 0, 0); }\n"
"#endif\n";

static const char builtin_gfx_h[] =
"#pragma once\n"
"#define PX_USER_GFX\n"
"#include \"px.h\"\n"
"#define FONT_MAGIC 0x544E4F46\n"
"typedef struct { uint8_t Blue; uint8_t Green; uint8_t Red; uint8_t Reserved; } UserPixel;\n"
"typedef struct __attribute__((packed)) { int width; int rows; int bitmap_left; int bitmap_top; int advance_x; uint32_t pixel_offset; } GlyphMetrics;\n"
"typedef struct __attribute__((packed)) { uint32_t magic; uint32_t glyph_count; uint32_t bitmap_size; uint32_t reserved; } FontHeader;\n"
"static UserPixel* user_fb = 0;\n"
"static const FontHeader* font_hdr = 0;\n"
"static const GlyphMetrics* font_metrics = 0;\n"
"static const uint8_t* font_bitmaps = 0;\n"
"static uint8_t font_tmp_buf[24576];\n"
"static inline void font_init_shm(void) {\n"
"  if (font_hdr && font_hdr->magic == FONT_MAGIC) return;\n"
"  void* shm = sys_shm_map(0);\n"
"  if (!shm) { int id = sys_shm_alloc(65536); if (id < 0) return; shm = sys_shm_map(id); if (!shm) return; }\n"
"  FontHeader* hdr = (FontHeader*)shm;\n"
"  if (hdr->magic != FONT_MAGIC) {\n"
"    int n = fs_read(\"/system/font.bin\", font_tmp_buf, 24576);\n"
"    if (n < (int)sizeof(FontHeader)) return;\n"
"    uint8_t* dst = (uint8_t*)shm;\n"
"    for (int i = 0; i < n; i++) dst[i] = font_tmp_buf[i];\n"
"    if (hdr->magic != FONT_MAGIC) return;\n"
"  }\n"
"  font_hdr = hdr;\n"
"  font_metrics = (const GlyphMetrics*)((const uint8_t*)shm + sizeof(FontHeader));\n"
"  font_bitmaps = (const uint8_t*)shm + sizeof(FontHeader) + hdr->glyph_count * sizeof(GlyphMetrics);\n"
"}\n"
"static inline void gfx_init(void) { if (!user_fb) user_fb = (UserPixel*)sys_map_fb(); font_init_shm(); }\n"
"static inline GlyphMetrics get_glyph_metrics(char c) {\n"
"  uint8_t uc = (uint8_t)c;\n"
"  if (!font_hdr || !font_metrics || uc >= font_hdr->glyph_count) { GlyphMetrics empty = {0,0,0,0,0,0}; return empty; }\n"
"  return font_metrics[uc];\n"
"}\n"
"static inline void swapBuffers(void) { sys_fb_flush(); }\n"
"static inline void drawPoint(uint32_t x, uint32_t y, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {\n"
"  if (!user_fb || x >= 1920 || y >= 1080 || a == 0) return;\n"
"  uint32_t idx = y * 1920 + x;\n"
"  if (a == 255) { ((uint32_t*)user_fb)[idx] = ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b; return; }\n"
"  uint8_t br = user_fb[idx].Red, bg = user_fb[idx].Green, bb = user_fb[idx].Blue;\n"
"  user_fb[idx].Red = (uint8_t)(((r * a) + (br * (255 - a))) >> 8);\n"
"  user_fb[idx].Green = (uint8_t)(((g * a) + (bg * (255 - a))) >> 8);\n"
"  user_fb[idx].Blue = (uint8_t)(((b * a) + (bb * (255 - a))) >> 8);\n"
"}\n"
"static inline void drawRect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {\n"
"  if (!user_fb || x >= 1920 || y >= 1080 || w == 0 || h == 0 || a == 0) return;\n"
"  if (x + w > 1920) w = 1920 - x;\n"
"  if (y + h > 1080) h = 1080 - y;\n"
"  if (a == 255) {\n"
"    uint32_t col = ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;\n"
"    uint32_t* fb32 = (uint32_t*)user_fb;\n"
"    for (uint32_t i = 0; i < h; i++) {\n"
"      uint32_t* p = fb32 + (y + i) * 1920 + x;\n"
"      uint32_t* end = p + w;\n"
"      while (p < end) *p++ = col;\n"
"    }\n"
"    return;\n"
"  }\n"
"  for (uint32_t i = 0; i < h; i++) for (uint32_t j = 0; j < w; j++) drawPoint(x + j, y + i, r, g, b, a);\n"
"}\n"
"static inline void fillScreen(uint8_t r, uint8_t g, uint8_t b, uint8_t a) { drawRect(0, 0, 1920, 1080, r, g, b, a); }\n"
"static inline void drawLine(int x0, int y0, int x1, int y1, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {\n"
"  int dx = x1 - x0; if (dx < 0) dx = -dx; int dy = y1 - y0; if (dy < 0) dy = -dy;\n"
"  int sx = x0 < x1 ? 1 : -1; int sy = y0 < y1 ? 1 : -1; int err = dx - dy;\n"
"  for (;;) { drawPoint((uint32_t)x0, (uint32_t)y0, r, g, b, a); if (x0 == x1 && y0 == y1) break; int e2 = 2 * err; if (e2 > -dy) { err -= dy; x0 += sx; } if (e2 < dx) { err += dx; y0 += sy; } }\n"
"}\n"
"static inline uint32_t gfx_isqrt64(uint64_t n) { uint64_t x = n, y = (x + 1) >> 1; while (y < x) { x = y; y = (x + n / x) >> 1; } return (uint32_t)x; }\n"
"static inline void fillRoundedRect(int x, int y, int width, int height, int xRadius, int yRadius, int mode, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {\n"
"  if (width <= 0 || height <= 0 || a == 0) return;\n"
"  int rx = xRadius, ry = yRadius;\n"
"  if (mode == QT_RELATIVE_SIZE) { rx = (width * xRadius) / 200; ry = (height * yRadius) / 200; }\n"
"  if (rx < 0) rx = 0; if (ry < 0) ry = 0;\n"
"  if (rx > width / 2) rx = width / 2; if (ry > height / 2) ry = height / 2;\n"
"  if (rx == 0 || ry == 0) { drawRect((uint32_t)x, (uint32_t)y, (uint32_t)width, (uint32_t)height, r, g, b, a); return; }\n"
"  if (height - 2 * ry > 0) drawRect((uint32_t)x, (uint32_t)(y + ry), (uint32_t)width, (uint32_t)(height - 2 * ry), r, g, b, a);\n"
"  if (width - 2 * rx > 0) { drawRect((uint32_t)(x + rx), (uint32_t)y, (uint32_t)(width - 2 * rx), (uint32_t)ry, r, g, b, a); drawRect((uint32_t)(x + rx), (uint32_t)(y + height - ry), (uint32_t)(width - 2 * rx), (uint32_t)ry, r, g, b, a); }\n"
"  int64_t rx2 = (int64_t)(2 * rx) * (2 * rx); int64_t ry2 = (int64_t)(2 * ry) * (2 * ry);\n"
"  int64_t target = rx2 * ry2; int64_t norm = 2 * gfx_isqrt64((uint64_t)(rx2 * ry2 * (rx2 + ry2))); if (norm == 0) norm = 1;\n"
"  int64_t cxs[2]; cxs[0] = 2 * (x + rx) - 1; cxs[1] = 2 * (x + width - rx) - 1;\n"
"  int64_t cys[2]; cys[0] = 2 * (y + ry) - 1; cys[1] = 2 * (y + height - ry) - 1;\n"
"  for (int cyi = 0; cyi < 2; cyi++) {\n"
"    int ys = (cyi == 0) ? (y - 1) : (y + height - ry); int ye = (cyi == 0) ? (y + ry - 1) : (y + height);\n"
"    for (int cxi = 0; cxi < 2; cxi++) {\n"
"      int xs = (cxi == 0) ? (x - 1) : (x + width - rx); int xe = (cxi == 0) ? (x + rx - 1) : (x + width);\n"
"      for (int py = ys; py <= ye; py++) {\n"
"        int64_t dy = 2 * py - cys[cyi], dy2 = dy * dy * rx2;\n"
"        for (int px = xs; px <= xe; px++) {\n"
"          int64_t dx = 2 * px - cxs[cxi], val = dx * dx * ry2 + dy2;\n"
"          if (val <= target) drawPoint((uint32_t)px, (uint32_t)py, r, g, b, a);\n"
"          else if (val < target + norm) { int64_t dist = ((val - target) * 256) / norm; uint8_t al = (uint8_t)(((256 - dist) * a) / 256); if (al > 0) drawPoint((uint32_t)px, (uint32_t)py, r, g, b, al); }\n"
"        }\n"
"      }\n"
"    }\n"
"  }\n"
"}\n"
"static inline void drawChar(char c, int32_t start_x, int32_t start_y, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {\n"
"  GlyphMetrics glyph = get_glyph_metrics(c);\n"
"  if (glyph.width == 0 || glyph.rows == 0 || !font_bitmaps) return;\n"
"  int32_t gx = start_x + glyph.bitmap_left; int32_t gy = start_y - glyph.bitmap_top;\n"
"  if (gx + glyph.width <= 0 || gx >= 1920 || gy + glyph.rows <= 0 || gy >= 1080) return;\n"
"  for (int row = 0; row < glyph.rows; row++) {\n"
"    int32_t py = gy + row; if (py < 0 || py >= 1080) continue;\n"
"    for (int col = 0; col < glyph.width; col++) {\n"
"      int32_t px = gx + col; if (px < 0 || px >= 1920) continue;\n"
"      uint32_t idx = glyph.pixel_offset + (uint32_t)(row * glyph.width + col);\n"
"      if (idx >= font_hdr->bitmap_size) continue;\n"
"      uint8_t alpha = font_bitmaps[idx];\n"
"      if (alpha > 0) { uint8_t fa = (uint8_t)(((uint32_t)alpha * (uint32_t)a) / 255); if (fa > 0) drawPoint((uint32_t)px, (uint32_t)py, r, g, b, fa); }\n"
"    }\n"
"  }\n"
"}\n"
"static inline void drawText(const char* str, int32_t start_x, int32_t start_y, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {\n"
"  if (!str) return; int32_t cx = start_x;\n"
"  for (int i = 0; str[i] != '\\0'; i++) { drawChar(str[i], cx, start_y, r, g, b, a); cx += get_glyph_metrics(str[i]).advance_x; }\n"
"}\n"
"static inline uint32_t measureText(const char* str) {\n"
"  if (!str) return 0; uint32_t w = 0;\n"
"  for (int i = 0; str[i] != '\\0'; i++) w += get_glyph_metrics(str[i]).advance_x; return w;\n"
"}\n";

static const char builtin_wm_h[] =
"#pragma once\n"
"#define MAX_WINDOWS 16\n"
"#define MAX_DRAW_COMMANDS 64\n"
"#define MAX_BUTTONS 16\n"
"#define TITLE_BAR_HEIGHT 30\n"
"typedef struct { uint8_t r, g, b, a; } PxColor;\n"
"#define COLOR(r, g, b) ((PxColor){(r), (g), (b), 255})\n"
"#define COLORA(r, g, b, a) ((PxColor){(r), (g), (b), (a)})\n"
"typedef enum { WIN_FRAMELESS = 0, WIN_DEFAULT = 1 } WindowFlags;\n"
"typedef enum { CMD_RECT, CMD_ROUND_RECT, CMD_TEXT } DrawCmdType;\n"
"typedef struct { DrawCmdType type; int32_t x, y, w, h; uint32_t rx, ry; PxColor color; char text[64]; } DrawCommand;\n"
"typedef struct Window Window;\n"
"typedef struct { bool active; int32_t x, y, w, h; char label[32]; PxColor color; void (*on_click)(Window* win); } Button;\n"
"struct Window {\n"
"  bool in_use; int32_t x, y, w, h; uint32_t flags; char title[64]; PxColor bg_color; bool visible;\n"
"  DrawCommand cmds[MAX_DRAW_COMMANDS]; uint32_t cmd_count;\n"
"  Button buttons[MAX_BUTTONS]; uint32_t btn_count;\n"
"  void (*clear)(Window* self, PxColor color);\n"
"  void (*drawRect)(Window* self, int32_t rx, int32_t ry, int32_t rw, int32_t rh, PxColor color);\n"
"  void (*fillRoundedRect)(Window* self, int32_t rx, int32_t ry, int32_t rw, int32_t rh, uint32_t rad, PxColor color);\n"
"  void (*drawText)(Window* self, const char* text, int32_t rx, int32_t ry, PxColor color);\n"
"  void (*addButton)(Window* self, const char* label, int32_t rx, int32_t ry, int32_t rw, int32_t rh, PxColor color, void (*on_click)(Window*));\n"
"};\n"
"#define CALL(obj, method, ...) (obj)->method((obj), ##__VA_ARGS__)\n"
"typedef struct { Window pool[MAX_WINDOWS]; Window* z_order[MAX_WINDOWS]; uint32_t count; Window* dragged_win; int32_t drag_offset_x; int32_t drag_offset_y; uint32_t prev_buttons; PxMouse mouse; } WindowManager;\n"
"static inline void _win_clear(Window* self, PxColor color) { if (!self) return; self->bg_color = color; self->cmd_count = 0; self->btn_count = 0; }\n"
"static inline void _win_draw_rect(Window* self, int32_t rx, int32_t ry, int32_t rw, int32_t rh, PxColor color) {\n"
"  if (!self || self->cmd_count >= MAX_DRAW_COMMANDS) return;\n"
"  DrawCommand* c = &self->cmds[self->cmd_count++]; c->type = CMD_RECT; c->x = rx; c->y = ry; c->w = rw; c->h = rh; c->color = color;\n"
"}\n"
"static inline void _win_fill_round_rect(Window* self, int32_t rx, int32_t ry, int32_t rw, int32_t rh, uint32_t rad, PxColor color) {\n"
"  if (!self || self->cmd_count >= MAX_DRAW_COMMANDS) return;\n"
"  DrawCommand* c = &self->cmds[self->cmd_count++]; c->type = CMD_ROUND_RECT; c->x = rx; c->y = ry; c->w = rw; c->h = rh; c->rx = rad; c->ry = rad; c->color = color;\n"
"}\n"
"static inline void _win_draw_text(Window* self, const char* text, int32_t rx, int32_t ry, PxColor color) {\n"
"  if (!self || !text || self->cmd_count >= MAX_DRAW_COMMANDS) return;\n"
"  DrawCommand* c = &self->cmds[self->cmd_count++]; c->type = CMD_TEXT; c->x = rx; c->y = ry; c->color = color;\n"
"  int i = 0; while (text[i] && i < 63) { c->text[i] = text[i]; i++; } c->text[i] = '\\0';\n"
"}\n"
"static inline void _win_add_button(Window* self, const char* label, int32_t rx, int32_t ry, int32_t rw, int32_t rh, PxColor color, void (*on_click)(Window*)) {\n"
"  if (!self || self->btn_count >= MAX_BUTTONS) return;\n"
"  Button* b = &self->buttons[self->btn_count++]; b->active = true; b->x = rx; b->y = ry; b->w = rw; b->h = rh; b->color = color; b->on_click = on_click;\n"
"  int i = 0; while (label && label[i] && i < 31) { b->label[i] = label[i]; i++; } b->label[i] = '\\0';\n"
"}\n"
"static inline void wm_init(WindowManager* wm) {\n"
"  wm->count = 0; wm->dragged_win = 0; wm->prev_buttons = 0; wm->mouse = (PxMouse){0, 0, 0};\n"
"  for (int i = 0; i < MAX_WINDOWS; i++) wm->pool[i].in_use = false;\n"
"}\n"
"static inline Window* addWindow(WindowManager* wm, const char* title, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t flags) {\n"
"  if (!wm || wm->count >= MAX_WINDOWS) return 0;\n"
"  Window* win = 0; for (int i = 0; i < MAX_WINDOWS; i++) { if (!wm->pool[i].in_use) { win = &wm->pool[i]; break; } }\n"
"  if (!win) return 0;\n"
"  win->in_use = true; win->x = x; win->y = y; win->w = w; win->h = h; win->flags = flags; win->visible = true;\n"
"  win->bg_color = COLOR(32, 32, 36); win->cmd_count = 0; win->btn_count = 0;\n"
"  int i = 0; while (title && title[i] && i < 63) { win->title[i] = title[i]; i++; } win->title[i] = '\\0';\n"
"  win->clear = _win_clear; win->drawRect = _win_draw_rect; win->fillRoundedRect = _win_fill_round_rect; win->drawText = _win_draw_text; win->addButton = _win_add_button;\n"
"  wm->z_order[wm->count++] = win; return win;\n"
"}\n"
"static inline void wm_bring_to_front(WindowManager* wm, Window* target) {\n"
"  int idx = -1; for (uint32_t i = 0; i < wm->count; i++) { if (wm->z_order[i] == target) { idx = i; break; } }\n"
"  if (idx != -1 && idx < (int)(wm->count - 1)) { for (uint32_t i = idx; i < wm->count - 1; i++) wm->z_order[i] = wm->z_order[i + 1]; wm->z_order[wm->count - 1] = target; }\n"
"}\n"
"static inline void wm_update(WindowManager* wm) {\n"
"  if (wm->dragged_win) get_mouse(&wm->mouse); else wait_mouse(&wm->mouse);\n"
"  int32_t mx = (int32_t)wm->mouse.x; int32_t my = (int32_t)wm->mouse.y;\n"
"  bool left_down = (wm->mouse.buttons & MOUSE_LEFT) != 0; bool left_pressed = left_down && !(wm->prev_buttons & MOUSE_LEFT);\n"
"  if (left_pressed) {\n"
"    for (int i = (int)wm->count - 1; i >= 0; i--) {\n"
"      Window* w = wm->z_order[i]; if (!w->visible) continue;\n"
"      if (mx >= w->x && mx <= w->x + w->w && my >= w->y && my <= w->y + w->h) {\n"
"        wm_bring_to_front(wm, w); int32_t title_h = (w->flags & WIN_DEFAULT) ? TITLE_BAR_HEIGHT : 0;\n"
"        if (title_h > 0 && my <= w->y + title_h) {\n"
"          if (mx >= w->x + w->w - 26) w->visible = false;\n"
"          else { wm->dragged_win = w; wm->drag_offset_x = mx - w->x; wm->drag_offset_y = my - w->y; }\n"
"          break;\n"
"        }\n"
"        int32_t client_x = w->x; int32_t client_y = w->y + title_h;\n"
"        for (uint32_t b_idx = 0; b_idx < w->btn_count; b_idx++) {\n"
"          Button* btn = &w->buttons[b_idx]; if (!btn->active) continue;\n"
"          int32_t bx = client_x + btn->x; int32_t by = client_y + btn->y;\n"
"          if (mx >= bx && mx <= bx + btn->w && my >= by && my <= by + btn->h) { if (btn->on_click) btn->on_click(w); break; }\n"
"        }\n"
"        break;\n"
"      }\n"
"    }\n"
"  }\n"
"  if (left_down && wm->dragged_win) { wm->dragged_win->x = mx - wm->drag_offset_x; int32_t new_y = my - wm->drag_offset_y; wm->dragged_win->y = (new_y < 0) ? 0 : new_y; }\n"
"  else wm->dragged_win = 0;\n"
"  wm->prev_buttons = wm->mouse.buttons;\n"
"}\n"
"static inline void wm_render(WindowManager* wm) {\n"
"  fillScreen(18, 82, 138, 255); int32_t mx = (int32_t)wm->mouse.x; int32_t my = (int32_t)wm->mouse.y;\n"
"  for (uint32_t i = 0; i < wm->count; i++) {\n"
"    Window* w = wm->z_order[i]; if (!w || !w->visible) continue;\n"
"    int32_t title_h = (w->flags & WIN_DEFAULT) ? TITLE_BAR_HEIGHT : 0;\n"
"    int32_t win_x = (w->x < 0) ? 0 : w->x; int32_t win_y = (w->y < 0) ? 0 : w->y;\n"
"    int32_t win_w = w->w - (win_x - w->x); int32_t win_h = w->h - (win_y - w->y);\n"
"    if (win_w > 0 && win_h > 0) {\n"
"      if (w->flags & WIN_DEFAULT) {\n"
"        int32_t bx = (w->x - 1 < 0) ? 0 : (w->x - 1); int32_t by = (w->y - 1 < 0) ? 0 : (w->y - 1);\n"
"        int32_t bw = (w->w + 2) - (bx - (w->x - 1)); int32_t bh = (w->h + 2) - (by - (w->y - 1));\n"
"        fillRoundedRect(bx, by, bw, bh, 8, 8, QT_ABSOLUTE_SIZE, 65, 65, 72, 255);\n"
"        fillRoundedRect(win_x, win_y, win_w, win_h, 8, 8, QT_ABSOLUTE_SIZE, w->bg_color.r, w->bg_color.g, w->bg_color.b, 255);\n"
"        int32_t th = TITLE_BAR_HEIGHT - (win_y - w->y);\n"
"        if (th > 0) fillRoundedRect(win_x, win_y, win_w, th, 8, 8, QT_ABSOLUTE_SIZE, 24, 24, 28, 255);\n"
"        if (w->y + 20 >= 0) drawText(w->title, w->x + 12, w->y + 20, 230, 230, 235, 255);\n"
"        if (w->x + w->w - 24 >= 0 && w->y + 6 >= 0) fillRoundedRect(w->x + w->w - 24, w->y + 6, 18, 18, 4, 4, QT_ABSOLUTE_SIZE, 232, 17, 35, 255);\n"
"      } else {\n"
"        drawRect(win_x, win_y, win_w, win_h, w->bg_color.r, w->bg_color.g, w->bg_color.b, w->bg_color.a);\n"
"      }\n"
"    }\n"
"    int32_t client_x = w->x; int32_t client_y = w->y + title_h; int32_t client_w = w->w; int32_t client_h = w->h - title_h;\n"
"    for (uint32_t c_idx = 0; c_idx < w->cmd_count; c_idx++) {\n"
"      DrawCommand* cmd = &w->cmds[c_idx];\n"
"      if (cmd->type == CMD_TEXT) {\n"
"        int32_t tx = client_x + cmd->x; int32_t ty = client_y + cmd->y;\n"
"        if (cmd->x >= 0 && cmd->y >= 0 && cmd->y <= client_h && ty >= 0) drawText(cmd->text, tx, ty, cmd->color.r, cmd->color.g, cmd->color.b, cmd->color.a);\n"
"        continue;\n"
"      }\n"
"      int32_t x1 = (cmd->x < 0) ? 0 : cmd->x; int32_t y1 = (cmd->y < 0) ? 0 : cmd->y;\n"
"      int32_t x2 = (cmd->x + cmd->w > client_w) ? client_w : (cmd->x + cmd->w); int32_t y2 = (cmd->y + cmd->h > client_h) ? client_h : (cmd->y + cmd->h);\n"
"      int32_t sx1 = client_x + x1; int32_t sy1 = client_y + y1; int32_t sx2 = client_x + x2; int32_t sy2 = client_y + y2;\n"
"      if (sx1 < 0) sx1 = 0; if (sy1 < 0) sy1 = 0; if (sx1 >= sx2 || sy1 >= sy2) continue;\n"
"      if (cmd->type == CMD_RECT) drawRect(sx1, sy1, sx2 - sx1, sy2 - sy1, cmd->color.r, cmd->color.g, cmd->color.b, cmd->color.a);\n"
"      else if (cmd->type == CMD_ROUND_RECT) fillRoundedRect(sx1, sy1, sx2 - sx1, sy2 - sy1, cmd->rx, cmd->ry, QT_ABSOLUTE_SIZE, cmd->color.r, cmd->color.g, cmd->color.b, cmd->color.a);\n"
"    }\n"
"    for (uint32_t b_idx = 0; b_idx < w->btn_count; b_idx++) {\n"
"      Button* btn = &w->buttons[b_idx]; if (!btn->active) continue;\n"
"      int32_t bx1 = client_x + btn->x; int32_t by1 = client_y + btn->y; int32_t bx2 = bx1 + btn->w; int32_t by2 = by1 + btn->h;\n"
"      bool hovered = (mx >= bx1 && mx <= bx2 && my >= by1 && my <= by2);\n"
"      if (bx1 < 0) bx1 = 0; if (by1 < 0) by1 = 0; if (bx1 >= bx2 || by1 >= by2) continue;\n"
"      uint8_t r = hovered ? (btn->color.r + 25 > 255 ? 255 : btn->color.r + 25) : btn->color.r;\n"
"      uint8_t g = hovered ? (btn->color.g + 25 > 255 ? 255 : btn->color.g + 25) : btn->color.g;\n"
"      uint8_t b = hovered ? (btn->color.b + 25 > 255 ? 255 : btn->color.b + 25) : btn->color.b;\n"
"      fillRoundedRect(bx1, by1, bx2 - bx1, by2 - by1, 6, 6, QT_ABSOLUTE_SIZE, r, g, b, 255);\n"
"      if (client_y + btn->y + (btn->h / 2) + 5 >= 0) drawText(btn->label, client_x + btn->x + 14, client_y + btn->y + (btn->h / 2) + 5, 255, 255, 255, 255);\n"
"    }\n"
"  }\n"
"  swapBuffers();\n"
"}\n";

/* ---------------- Препроцессор (#include, #define, #ifdef) ---------------- */
static int find_macro(const char* name) {
    for (int i = nmacros - 1; i >= 0; i--) {
        if (c_strcmp(macros[i].name, name) == 0) return i;
    }
    return -1;
}

static int already_included(const char* fname) {
    for (int i = 0; i < nincluded; i++) {
        if (c_strcmp(included_files[i], fname) == 0) return 1;
    }
    return 0;
}

static void mark_included(const char* fname) {
    if (nincluded < INC_MAX && !already_included(fname)) {
        c_strcpy(included_files[nincluded++], fname, 64);
    }
}

static void pp_emit_char(char c) {
    if (pp_len < SRC_MAX - 1) pp_buf[pp_len++] = c;
}

static void pp_process(const char* src, int len, const char* filename) {
    int i = 0;
    int cond_stack[16];
    int cond_depth = 0;
    int active = 1;

    while (i < len) {
        char c = src[i];
        /* Комментарии пропускаем прямо в препроцессоре */
        if (c == '/' && i + 1 < len && src[i + 1] == '/') {
            while (i < len && src[i] != '\n') i++;
            continue;
        }
        if (c == '/' && i + 1 < len && src[i + 1] == '*') {
            i += 2;
            while (i + 1 < len && !(src[i] == '*' && src[i + 1] == '/')) {
                if (src[i] == '\n') pp_emit_char('\n');
                i++;
            }
            if (i + 1 < len) i += 2;
            continue;
        }
        if (c == '"' || c == '\'') {
            if (active) pp_emit_char(c);
            char q = c; i++;
            while (i < len && src[i] != q) {
                if (src[i] == '\\' && i + 1 < len) {
                    if (active) { pp_emit_char(src[i]); pp_emit_char(src[i + 1]); }
                    i += 2; continue;
                }
                if (active) pp_emit_char(src[i]);
                i++;
            }
            if (i < len) { if (active) pp_emit_char(src[i]); i++; }
            continue;
        }

        if (c == '#') {
            i++;
            while (i < len && (src[i] == ' ' || src[i] == '\t')) i++;
            char dir[32]; int dl = 0;
            while (i < len && ((src[i] >= 'a' && src[i] <= 'z') || (src[i] >= 'A' && src[i] <= 'Z') || src[i] == '_')) {
                if (dl < 31) dir[dl++] = src[i];
                i++;
            }
            dir[dl] = '\0';
            while (i < len && (src[i] == ' ' || src[i] == '\t')) i++;

            /* Читаем остаток директивы с учётом переноса строк '\' */
            char linebuf[512]; int ll = 0;
            while (i < len) {
                if (src[i] == '\\' && i + 1 < len && src[i + 1] == '\n') { i += 2; continue; }
                if (src[i] == '\n') { pp_emit_char('\n'); i++; break; }
                if (src[i] != '\r' && ll < 510) linebuf[ll++] = src[i];
                i++;
            }
            linebuf[ll] = '\0';

            if (c_strcmp(dir, "ifdef") == 0 || c_strcmp(dir, "ifndef") == 0) {
                char mname[48]; int ml = 0; int p = 0;
                while (linebuf[p] && linebuf[p] != ' ' && linebuf[p] != '\t' && ml < 47) mname[ml++] = linebuf[p++];
                mname[ml] = '\0';
                int found = (find_macro(mname) >= 0);
                int ok = (dir[2] == 'd') ? found : !found;
                if (cond_depth < 16) cond_stack[cond_depth++] = active;
                active = active && ok;
            } else if (c_strcmp(dir, "else") == 0) {
                if (cond_depth > 0) active = cond_stack[cond_depth - 1] && !active;
            } else if (c_strcmp(dir, "endif") == 0) {
                if (cond_depth > 0) active = cond_stack[--cond_depth];
            } else if (!active) {
                continue;
            } else if (c_strcmp(dir, "pragma") == 0) {
                if (filename && linebuf[0] == 'o' && linebuf[1] == 'n' && linebuf[2] == 'c' && linebuf[3] == 'e') {
                    mark_included(filename);
                }
            } else if (c_strcmp(dir, "define") == 0) {
                int p = 0; char mname[48]; int ml = 0;
                while (linebuf[p] && ((linebuf[p] >= 'a' && linebuf[p] <= 'z') || (linebuf[p] >= 'A' && linebuf[p] <= 'Z') || (linebuf[p] >= '0' && linebuf[p] <= '9') || linebuf[p] == '_')) {
                    if (ml < 47) mname[ml++] = linebuf[p];
                    p++;
                }
                mname[ml] = '\0';
                if (ml > 0 && nmacros < DEF_MAX) {
                    Macro* m = &macros[nmacros++];
                    c_strcpy(m->name, mname, 48);
                    m->has_args = 0; m->nargs = 0; m->is_variadic = 0; m->body[0] = '\0';
                    if (linebuf[p] == '(') {
                        m->has_args = 1; p++;
                        while (linebuf[p] && linebuf[p] != ')') {
                            while (linebuf[p] == ' ' || linebuf[p] == '\t' || linebuf[p] == ',') p++;
                            if (linebuf[p] == ')') break;
                            if (linebuf[p] == '.' && linebuf[p + 1] == '.' && linebuf[p + 2] == '.') {
                                m->is_variadic = 1; p += 3;
                            } else {
                                char an[32]; int al = 0;
                                while (linebuf[p] && linebuf[p] != ',' && linebuf[p] != ')' && linebuf[p] != ' ') {
                                    if (al < 31) an[al++] = linebuf[p];
                                    p++;
                                }
                                an[al] = '\0';
                                if (m->nargs < 8 && al > 0) c_strcpy(m->args[m->nargs++], an, 32);
                            }
                        }
                        if (linebuf[p] == ')') p++;
                    }
                    while (linebuf[p] == ' ' || linebuf[p] == '\t') p++;
                    c_strcpy(m->body, &linebuf[p], 256);
                }
            } else if (c_strcmp(dir, "include") == 0) {
                int p = 0;
                while (linebuf[p] && linebuf[p] != '"' && linebuf[p] != '<') p++;
                if (linebuf[p]) {
                    char endq = (linebuf[p] == '"') ? '"' : '>';
                    p++;
                    char incname[64]; int il = 0;
                    while (linebuf[p] && linebuf[p] != endq && il < 63) incname[il++] = linebuf[p++];
                    incname[il] = '\0';
                    if (already_included(incname)) continue;

                    static char inc_buf[16384];
                    int ilen = -1;
#ifndef HOST_TEST
                    ilen = fs_read(incname, inc_buf, sizeof(inc_buf) - 1);
                    if (ilen < 0) {
                        char alt[80]; int ap = 0;
                        const char* pfx = "/include/";
                        for (int k = 0; pfx[k]; k++) alt[ap++] = pfx[k];
                        for (int k = 0; incname[k] && ap < 78; k++) alt[ap++] = incname[k];
                        alt[ap] = '\0';
                        ilen = fs_read(alt, inc_buf, sizeof(inc_buf) - 1);
                    }
#endif
                    if (ilen > 0) {
                        inc_buf[ilen] = '\0';
                        pp_process(inc_buf, ilen, incname);
                    } else if (c_strcmp(incname, "px.h") == 0) {
                        pp_process(builtin_px_h, c_strlen(builtin_px_h), "px.h");
                    } else if (c_strcmp(incname, "gfx.h") == 0) {
                        pp_process(builtin_gfx_h, c_strlen(builtin_gfx_h), "gfx.h");
                    } else if (c_strcmp(incname, "wm.h") == 0) {
                        pp_process(builtin_wm_h, c_strlen(builtin_wm_h), "wm.h");
                    } else if (c_strcmp(incname, "stdint.h") == 0 || c_strcmp(incname, "stddef.h") == 0 || c_strcmp(incname, "stdbool.h") == 0) {
                        mark_included(incname);
                    }
                }
            }
            continue;
        }

        if (active) pp_emit_char(c);
        i++;
    }
    pp_buf[pp_len] = '\0';
}

/* ---------------- Лексер (с раскрытием макросов!) ---------------- */
static int is_alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
static int is_digit(char c) { return c >= '0' && c <= '9'; }
static int is_alnum(char c) { return is_alpha(c) || is_digit(c); }

static void tok_name(const Token* t, char* out, int max) {
    int n = t->len < max - 1 ? t->len : max - 1;
    for (int i = 0; i < n; i++) out[i] = text_pool[t->pos + i];
    out[n] = '\0';
}

static void lex_str(const char* s, int len, int cur_line) {
    int i = 0;
    while (i < len && ntoks < TOK_MAX - 1) {
        char c = s[i];
        if (c == '\n') { cur_line++; i++; continue; }
        if (c == ' ' || c == '\t' || c == '\r') { i++; continue; }

        if (is_digit(c)) {
            int start = text_pool_len;
            int64_t val = 0;
            if (c == '0' && i + 1 < len && (s[i + 1] == 'x' || s[i + 1] == 'X')) {
                i += 2;
                while (i < len) {
                    char hc = s[i];
                    if (hc >= '0' && hc <= '9') val = val * 16 + (hc - '0');
                    else if (hc >= 'a' && hc <= 'f') val = val * 16 + (hc - 'a' + 10);
                    else if (hc >= 'A' && hc <= 'F') val = val * 16 + (hc - 'A' + 10);
                    else break;
                    i++;
                }
            } else {
                while (i < len && is_digit(s[i])) { val = val * 10 + (s[i] - '0'); i++; }
            }
            while (i < len && (s[i] == 'u' || s[i] == 'U' || s[i] == 'l' || s[i] == 'L')) i++;
            toks[ntoks++] = (Token){ val, start, TK_NUM, 0, (uint32_t)cur_line };
            continue;
        }

        if (c == '\'') {
            i++;
            int64_t val = 0;
            if (i < len && s[i] == '\\') {
                i++;
                if (i < len) {
                    char esc = s[i++];
                    if (esc == 'n') val = '\n';
                    else if (esc == 't') val = '\t';
                    else if (esc == 'r') val = '\r';
                    else if (esc == '0') val = 0;
                    else val = (unsigned char)esc;
                }
            } else if (i < len) val = (unsigned char)s[i++];
            if (i < len && s[i] == '\'') i++;
            toks[ntoks++] = (Token){ val, 0, TK_NUM, 0, (uint32_t)cur_line };
            continue;
        }

        if (c == '"') {
            i++;
            int data_off = data_len;
            while (i < len && s[i] != '"') {
                char ch = s[i++];
                if (ch == '\\' && i < len) {
                    char esc = s[i++];
                    if (esc == 'n') ch = '\n';
                    else if (esc == 't') ch = '\t';
                    else if (esc == 'r') ch = '\r';
                    else if (esc == '0') ch = '\0';
                    else ch = esc;
                }
                if (data_len < DATA_MAX - 1) data_sec[data_len++] = (uint8_t)ch;
            }
            if (data_len < DATA_MAX) data_sec[data_len++] = 0;
            if (i < len && s[i] == '"') i++;
            toks[ntoks++] = (Token){ data_off, 0, TK_STR, 0, (uint32_t)cur_line };
            continue;
        }

        if (is_alpha(c)) {
            char name[64]; int nl = 0;
            while (i < len && is_alnum(s[i])) {
                if (nl < 63) name[nl++] = s[i];
                i++;
            }
            name[nl] = '\0';

            /* Пропускаем __attribute__((packed)) */
            if (c_strcmp(name, "__attribute__") == 0) {
                while (i < len && (s[i] == ' ' || s[i] == '\t')) i++;
                if (i < len && s[i] == '(') {
                    int dep = 1; i++;
                    while (i < len && dep > 0) {
                        if (s[i] == '(') dep++;
                        else if (s[i] == ')') dep--;
                        i++;
                    }
                }
                continue;
            }

            /* Раскрытие макроса */
            int mi = find_macro(name);
            if (mi >= 0) {
                Macro* m = &macros[mi];
                if (!m->has_args) {
                    lex_str(m->body, c_strlen(m->body), cur_line);
                    continue;
                } else {
                    int save_i = i;
                    while (i < len && (s[i] == ' ' || s[i] == '\t')) i++;
                    if (i < len && s[i] == '(') {
                        i++;
                        char margs[16][128]; int marg_cnt = 0;
                        int dep = 1, ap = 0;
                        while (i < len && dep > 0) {
                            char ch = s[i++];
                            if (ch == '(') dep++;
                            else if (ch == ')') {
                                dep--;
                                if (dep == 0) break;
                            } else if (ch == ',' && dep == 1 && marg_cnt < 15) {
                                margs[marg_cnt][ap] = '\0';
                                while (ap > 0 && margs[marg_cnt][0] == ' ') {
                                    for (int k = 0; margs[marg_cnt][k]; k++) margs[marg_cnt][k] = margs[marg_cnt][k + 1];
                                    ap--;
                                }
                                marg_cnt++; ap = 0;
                                continue;
                            }
                            if (ap < 127) margs[marg_cnt][ap++] = ch;
                        }
                        if (ap > 0 || marg_cnt > 0) {
                            margs[marg_cnt][ap] = '\0';
                            while (margs[marg_cnt][0] == ' ') {
                                for (int k = 0; margs[marg_cnt][k]; k++) margs[marg_cnt][k] = margs[marg_cnt][k + 1];
                            }
                            marg_cnt++;
                        }

                        /* Подстановка в body (включая ##__VA_ARGS__) */
                        char exp[512]; int ep = 0;
                        const char* b = m->body;
                        for (int bi = 0; b[bi] && ep < 500; ) {
                            if (b[bi] == ',' && b[bi + 1] == ' ' && b[bi + 2] == '#' && b[bi + 3] == '#' &&
                                b[bi + 4] == '_' && b[bi + 5] == '_') {
                                /* ##__VA_ARGS__ */
                                if (marg_cnt > m->nargs) {
                                    exp[ep++] = ','; exp[ep++] = ' ';
                                    for (int va = m->nargs; va < marg_cnt; va++) {
                                        if (va > m->nargs) { exp[ep++] = ','; exp[ep++] = ' '; }
                                        for (int k = 0; margs[va][k] && ep < 500; k++) exp[ep++] = margs[va][k];
                                    }
                                }
                                bi += 15; /* skip ", ##__VA_ARGS__" */
                                continue;
                            }
                            if (is_alpha(b[bi])) {
                                char id[48]; int il = 0;
                                while (b[bi] && is_alnum(b[bi])) { if (il < 47) id[il++] = b[bi]; bi++; }
                                id[il] = '\0';
                                int found_a = -1;
                                for (int a = 0; a < m->nargs; a++) {
                                    if (c_strcmp(m->args[a], id) == 0) { found_a = a; break; }
                                }
                                if (found_a >= 0 && found_a < marg_cnt) {
                                    for (int k = 0; margs[found_a][k] && ep < 500; k++) exp[ep++] = margs[found_a][k];
                                } else {
                                    for (int k = 0; id[k] && ep < 500; k++) exp[ep++] = id[k];
                                }
                                continue;
                            }
                            exp[ep++] = b[bi++];
                        }
                        exp[ep] = '\0';
                        lex_str(exp, ep, cur_line);
                        continue;
                    }
                    i = save_i;
                }
            }

            int start = text_pool_len;
            for (int k = 0; k < nl && text_pool_len < SRC_MAX - 1; k++) text_pool[text_pool_len++] = name[k];
            Token t = { 0, start, TK_IDENT, (uint16_t)nl, (uint32_t)cur_line };

            if      (c_strcmp(name, "void") == 0) t.kind = TK_VOID;
            else if (c_strcmp(name, "char") == 0) t.kind = TK_CHAR;
            else if (c_strcmp(name, "short") == 0) t.kind = TK_SHORT;
            else if (c_strcmp(name, "int") == 0) t.kind = TK_INT;
            else if (c_strcmp(name, "long") == 0) t.kind = TK_LONG;
            else if (c_strcmp(name, "unsigned") == 0) t.kind = TK_UNSIGNED;
            else if (c_strcmp(name, "signed") == 0) t.kind = TK_SIGNED;
            else if (c_strcmp(name, "static") == 0) t.kind = TK_STATIC;
            else if (c_strcmp(name, "const") == 0) t.kind = TK_CONST;
            else if (c_strcmp(name, "inline") == 0) t.kind = TK_INLINE;
            else if (c_strcmp(name, "volatile") == 0) t.kind = TK_VOLATILE;
            else if (c_strcmp(name, "extern") == 0) t.kind = TK_EXTERN;
            else if (c_strcmp(name, "struct") == 0) t.kind = TK_STRUCT;
            else if (c_strcmp(name, "union") == 0) t.kind = TK_UNION;
            else if (c_strcmp(name, "enum") == 0) t.kind = TK_ENUM;
            else if (c_strcmp(name, "typedef") == 0) t.kind = TK_TYPEDEF;
            else if (c_strcmp(name, "if") == 0) t.kind = TK_IF;
            else if (c_strcmp(name, "else") == 0) t.kind = TK_ELSE;
            else if (c_strcmp(name, "while") == 0) t.kind = TK_WHILE;
            else if (c_strcmp(name, "for") == 0) t.kind = TK_FOR;
            else if (c_strcmp(name, "do") == 0) t.kind = TK_DO;
            else if (c_strcmp(name, "switch") == 0) t.kind = TK_SWITCH;
            else if (c_strcmp(name, "case") == 0) t.kind = TK_CASE;
            else if (c_strcmp(name, "default") == 0) t.kind = TK_DEFAULT;
            else if (c_strcmp(name, "return") == 0) t.kind = TK_RETURN;
            else if (c_strcmp(name, "break") == 0) t.kind = TK_BREAK;
            else if (c_strcmp(name, "continue") == 0) t.kind = TK_CONTINUE;
            else if (c_strcmp(name, "sizeof") == 0) t.kind = TK_SIZEOF;
            else if (c_strcmp(name, "__asm__") == 0 || c_strcmp(name, "asm") == 0) t.kind = TK_ASM;

            toks[ntoks++] = t;
            continue;
        }

        if (i + 1 < len) {
            char c2 = s[i + 1];
            int k2 = 0;
            if (c == '=' && c2 == '=') k2 = TK_EQ;
            else if (c == '!' && c2 == '=') k2 = TK_NE;
            else if (c == '<' && c2 == '=') k2 = TK_LE;
            else if (c == '>' && c2 == '=') k2 = TK_GE;
            else if (c == '&' && c2 == '&') k2 = TK_AND;
            else if (c == '|' && c2 == '|') k2 = TK_OR;
            else if (c == '<' && c2 == '<') k2 = TK_SHL;
            else if (c == '>' && c2 == '>') k2 = TK_SHR;
            else if (c == '+' && c2 == '+') k2 = TK_INC;
            else if (c == '-' && c2 == '-') k2 = TK_DEC;
            else if (c == '+' && c2 == '=') k2 = TK_ADDEQ;
            else if (c == '-' && c2 == '=') k2 = TK_SUBEQ;
            else if (c == '*' && c2 == '=') k2 = TK_MULEQ;
            else if (c == '/' && c2 == '=') k2 = TK_DIVEQ;
            else if (c == '-' && c2 == '>') k2 = TK_ARROW;
            if (k2) { toks[ntoks++] = (Token){ 0, 0, (uint16_t)k2, 2, (uint32_t)cur_line }; i += 2; continue; }
        }

        toks[ntoks++] = (Token){ 0, 0, (uint16_t)(unsigned char)c, 1, (uint32_t)cur_line };
        i++;
    }
}

/* ---------------- Эмиттер x86-64 ---------------- */
static void emit1(uint8_t b) { if (code_len < OUT_MAX) code[code_len++] = b; }
static void emit2(uint8_t b1, uint8_t b2) { emit1(b1); emit1(b2); }
static void emit3(uint8_t b1, uint8_t b2, uint8_t b3) { emit1(b1); emit1(b2); emit1(b3); }
static void emit4(uint8_t b1, uint8_t b2, uint8_t b3, uint8_t b4) { emit2(b1, b2); emit2(b3, b4); }
static void emit32(int32_t v) {
    uint32_t u = (uint32_t)v;
    emit1((uint8_t)(u & 0xFF)); emit1((uint8_t)((u >> 8) & 0xFF));
    emit1((uint8_t)((u >> 16) & 0xFF)); emit1((uint8_t)((u >> 24) & 0xFF));
}
static void emit64(uint64_t u) { for (int i = 0; i < 8; i++) emit1((uint8_t)((u >> (i * 8)) & 0xFF)); }
static void patch32(int off, int32_t v) {
    uint32_t u = (uint32_t)v;
    code[off] = (uint8_t)(u & 0xFF); code[off + 1] = (uint8_t)((u >> 8) & 0xFF);
    code[off + 2] = (uint8_t)((u >> 16) & 0xFF); code[off + 3] = (uint8_t)((u >> 24) & 0xFF);
}
static void add_fix(int kind, int code_off, int target) {
    if (nfixes < FIX_MAX) { fixes[nfixes].kind = kind; fixes[nfixes].code_off = code_off; fixes[nfixes].target = target; nfixes++; }
}
static int emit_jmp(void) { emit1(0xE9); int p = code_len; emit32(0); return p; }
static int emit_jz(void) { emit3(0x48, 0x85, 0xC0); emit2(0x0F, 0x84); int p = code_len; emit32(0); return p; }
static int emit_jnz(void) { emit3(0x48, 0x85, 0xC0); emit2(0x0F, 0x85); int p = code_len; emit32(0); return p; }

/* ---------------- Парсер типов, структур, enum ---------------- */
static Token* cur(void) { return &toks[tidx]; }
static int accept(int k) { if (cur()->kind == k) { tidx++; return 1; } return 0; }
static void expect(int k, const char* msg) { if (!accept(k)) compile_error(cur()->line, msg); }

static int find_struct(const char* name) {
    for (int i = 0; i < nstructs; i++) if (c_strcmp(structs[i].name, name) == 0) return i;
    return -1;
}
static int find_typedef(const char* name) {
    for (int i = 0; i < ntypedefs; i++) if (c_strcmp(typedefs[i].name, name) == 0) return i;
    return -1;
}
static int find_enum(const char* name, int64_t* out) {
    for (int i = 0; i < nenums; i++) if (c_strcmp(enums[i].name, name) == 0) { *out = enums[i].val; return 1; }
    return 0;
}

static int type_align(Type t) {
    if (t.ptr > 0) return 8;
    if (t.base == TY_CHAR) return 1;
    if (t.base == TY_SHORT) return 2;
    if (t.base == TY_INT) return 4;
    if (t.base == TY_LONG) return 8;
    if (t.base == TY_STRUCT && t.struct_id >= 0) return structs[t.struct_id].align;
    return 8;
}

static int type_elem_size(Type t) {
    if (t.ptr > 0) return 8;
    if (t.base == TY_CHAR) return 1;
    if (t.base == TY_SHORT) return 2;
    if (t.base == TY_INT) return 4;
    if (t.base == TY_LONG) return 8;
    if (t.base == TY_STRUCT && t.struct_id >= 0) return structs[t.struct_id].size;
    return 8;
}

static int type_total_size(Type t) {
    int esz = type_elem_size(t);
    return (t.arr_len > 0) ? (esz * t.arr_len) : esz;
}

static int is_type_tok_at(int idx) {
    Token* t = &toks[idx];
    int k = t->kind;
    if (k == TK_VOID || k == TK_CHAR || k == TK_SHORT || k == TK_INT || k == TK_LONG ||
        k == TK_UNSIGNED || k == TK_SIGNED || k == TK_STATIC || k == TK_CONST ||
        k == TK_INLINE || k == TK_VOLATILE || k == TK_EXTERN || k == TK_STRUCT ||
        k == TK_UNION || k == TK_ENUM) return 1;
    if (k == TK_IDENT) {
        char name[48]; tok_name(t, name, sizeof(name));
        if (find_typedef(name) >= 0) return 1;
    }
    return 0;
}

static Type parse_type(void);

static int parse_struct_def(int packed) {
    char sname[48] = {0};
    if (cur()->kind == TK_IDENT) {
        tok_name(cur(), sname, sizeof(sname));
        tidx++;
    }
    int sid = (sname[0]) ? find_struct(sname) : -1;
    if (cur()->kind != '{') {
        if (sid < 0 && nstructs < STRUCT_MAX) {
            sid = nstructs++;
            c_strcpy(structs[sid].name, sname, 48);
            structs[sid].size = 0; structs[sid].align = 1; structs[sid].nfields = 0; structs[sid].packed = packed;
        }
        return sid;
    }
    if (sid < 0 && nstructs < STRUCT_MAX) {
        sid = nstructs++;
        c_strcpy(structs[sid].name, sname, 48);
    }
    StructDef* sd = &structs[sid];
    sd->size = 0; sd->align = 1; sd->nfields = 0; sd->packed = packed;
    tidx++; /* '{' */
    int off = 0;
    while (cur()->kind != '}' && cur()->kind != TK_EOF && !had_error) {
        Type bt = parse_type();
        for (;;) {
            Type ft = bt;
            while (accept('*')) ft.ptr++;
            char fname[48] = {0};
            if (accept('(')) {
                accept('*');
                if (cur()->kind == TK_IDENT) { tok_name(cur(), fname, sizeof(fname)); tidx++; }
                expect(')', "expected ')'");
                if (accept('(')) {
                    int dep = 1;
                    while (cur()->kind != TK_EOF && dep > 0) {
                        if (cur()->kind == '(') dep++;
                        else if (cur()->kind == ')') dep--;
                        tidx++;
                    }
                }
                ft.ptr = 1; ft.is_fn_ptr = 1;
            } else if (cur()->kind == TK_IDENT) {
                tok_name(cur(), fname, sizeof(fname));
                tidx++;
                if (accept('[')) {
                    if (cur()->kind == TK_NUM) { ft.arr_len = (int)cur()->val; tidx++; }
                    expect(']', "expected ']'");
                }
            }
            int fa = packed ? 1 : type_align(ft);
            if (fa > sd->align) sd->align = fa;
            off = (off + fa - 1) & ~(fa - 1);
            if (sd->nfields < FIELD_MAX) {
                Field* f = &sd->fields[sd->nfields++];
                c_strcpy(f->name, fname, 48);
                f->type = ft;
                f->offset = off;
            }
            off += type_total_size(ft);
            if (!accept(',')) break;
        }
        expect(';', "expected ';'");
    }
    expect('}', "expected '}'");
    sd->size = packed ? off : ((off + sd->align - 1) & ~(sd->align - 1));
    if (sd->size == 0) sd->size = 1;
    return sid;
}

static void parse_enum_def(void) {
    if (cur()->kind == TK_IDENT) tidx++;
    if (accept('{')) {
        int64_t val = 0;
        while (cur()->kind != '}' && cur()->kind != TK_EOF && !had_error) {
            if (cur()->kind == TK_IDENT) {
                char ename[48]; tok_name(cur(), ename, sizeof(ename)); tidx++;
                if (accept('=')) {
                    int neg = accept('-') ? -1 : 1;
                    if (cur()->kind == TK_NUM) { val = cur()->val * neg; tidx++; }
                }
                if (nenums < ENUM_MAX) {
                    c_strcpy(enums[nenums].name, ename, 48);
                    enums[nenums].val = val;
                    nenums++;
                }
                val++;
            }
            if (!accept(',')) break;
        }
        expect('}', "expected '}'");
    }
}

static Type parse_type(void) {
    Type t = { TY_INT, 0, 0, 0, -1, 0 };
    int seen = 0;
    for (;;) {
        int k = cur()->kind;
        if (k == TK_VOID) { t.base = TY_VOID; seen = 1; tidx++; }
        else if (k == TK_CHAR) { t.base = TY_CHAR; seen = 1; tidx++; }
        else if (k == TK_SHORT) { t.base = TY_SHORT; seen = 1; tidx++; }
        else if (k == TK_INT) { t.base = TY_INT; seen = 1; tidx++; }
        else if (k == TK_LONG) { t.base = TY_LONG; seen = 1; tidx++; }
        else if (k == TK_UNSIGNED) { t.is_unsigned = 1; seen = 1; tidx++; }
        else if (k == TK_SIGNED) { t.is_unsigned = 0; seen = 1; tidx++; }
        else if (k == TK_STATIC || k == TK_CONST || k == TK_INLINE || k == TK_VOLATILE || k == TK_EXTERN) { tidx++; }
        else if (k == TK_STRUCT || k == TK_UNION) {
            tidx++;
            t.base = TY_STRUCT;
            t.struct_id = parse_struct_def(0);
            seen = 1;
            break;
        } else if (k == TK_ENUM) {
            tidx++;
            parse_enum_def();
            t.base = TY_INT;
            seen = 1;
            break;
        } else if (k == TK_IDENT && !seen) {
            char name[48]; tok_name(cur(), name, sizeof(name));
            int td = find_typedef(name);
            if (td >= 0) { t = typedefs[td].type; seen = 1; tidx++; break; }
            break;
        } else break;
    }
    if (!seen) compile_error(cur()->line, "expected type");
    while (accept('*')) t.ptr++;
    return t;
}

static int find_sym(const char* name) {
    for (int i = nsyms - 1; i >= 0; i--) if (c_strcmp(syms[i].name, name) == 0) return i;
    return -1;
}
static int add_sym(const char* name, int kind, Type t, int offset) {
    if (nsyms >= SYM_MAX) { compile_error(cur()->line, "too many symbols"); return 0; }
    int idx = nsyms++;
    c_strcpy(syms[idx].name, name, 48);
    syms[idx].kind = kind; syms[idx].type = t; syms[idx].offset = offset; syms[idx].defined = 0;
    return idx;
}

/* ---------------- Кодогенерация загрузки/сохранения ---------------- */
static void emit_load(Type t) {
    if (t.ptr == 0 && t.base == TY_STRUCT) {
        int sz = type_elem_size(t);
        if (sz <= 1) emit3(0x0F, 0xB6, 0x00);
        else if (sz <= 2) emit3(0x0F, 0xB7, 0x00);
        else if (sz <= 4) emit2(0x8B, 0x00);
        else if (sz <= 8) emit3(0x48, 0x8B, 0x00);
        /* Если структура > 8 байт, в RAX остаётся её адрес! */
        return;
    }
    int sz = type_elem_size(t);
    if (sz == 1) {
        if (t.is_unsigned) emit3(0x0F, 0xB6, 0x00);
        else { emit4(0x48, 0x0F, 0xBE, 0x00); } /* movsx rax, byte [rax] */
    } else if (sz == 2) {
        if (t.is_unsigned) emit3(0x0F, 0xB7, 0x00);
        else { emit4(0x48, 0x0F, 0xBF, 0x00); } /* movsx rax, word [rax] */
    } else if (sz == 4) {
        if (t.is_unsigned) emit2(0x8B, 0x00);
        else emit3(0x48, 0x63, 0x00); /* movsxd rax, dword [rax] */
    } else {
        emit3(0x48, 0x8B, 0x00);
    }
}

static void emit_store_size(int sz) {
    emit1(0x59); /* pop rcx */
    if (sz == 1) emit2(0x88, 0x01);
    else if (sz == 2) emit3(0x66, 0x89, 0x01);
    else if (sz == 4) emit2(0x89, 0x01);
    else emit3(0x48, 0x89, 0x01);
}

static void emit_memcpy_rax_to_rcx(int sz) {
    /* rcx = dst, rax = src */
    for (int off = 0; off < sz; ) {
        if (off + 8 <= sz) {
            emit3(0x48, 0x8B, 0x90); emit32(off); /* mov rdx, [rax + off] */
            emit3(0x48, 0x89, 0x91); emit32(off); /* mov [rcx + off], rdx */
            off += 8;
        } else if (off + 4 <= sz) {
            emit2(0x8B, 0x90); emit32(off);
            emit2(0x89, 0x91); emit32(off);
            off += 4;
        } else {
            emit2(0x8A, 0x90); emit32(off);
            emit2(0x88, 0x91); emit32(off);
            off += 1;
        }
    }
}

static void emit_store(Type t) {
    if (t.ptr == 0 && t.base == TY_STRUCT && type_elem_size(t) > 8) {
        emit1(0x59); /* pop rcx (dst) */
        emit_memcpy_rax_to_rcx(type_elem_size(t));
        return;
    }
    emit_store_size(type_elem_size(t));
}

static void emit_addr_local(int off) { emit3(0x48, 0x8D, 0x85); emit32(off); }
static void emit_addr_global(int data_off) { emit3(0x48, 0x8D, 0x05); add_fix(FIX_DATA, code_len, data_off); emit32(0); }

static Type expr(void);
static Type assign_expr(void);
static Type unary_expr(void);
static int is_lvalue = 0;

/* Выделяет временный слот на стеке текущей функции для составного литерала (Type){...} */
static int alloc_temp_local(int sz) {
    sz = (sz + 7) & ~7;
    if (sz < 8) sz = 8;
    stack_off -= sz;
    return stack_off;
}

static void parse_init_into_local(Type t, int loc_off) {
    if (accept('{')) {
        if (t.ptr == 0 && t.base == TY_STRUCT && t.struct_id >= 0) {
            StructDef* sd = &structs[t.struct_id];
            int fi = 0;
            while (cur()->kind != '}' && cur()->kind != TK_EOF && !had_error) {
                assign_expr();
                if (fi < sd->nfields) {
                    Field* f = &sd->fields[fi];
                    int foff = loc_off + f->offset;
                    int fsz = type_elem_size(f->type);
                    if (fsz == 1)      { emit2(0x88, 0x85); emit32(foff); }
                    else if (fsz == 2) { emit3(0x66, 0x89, 0x85); emit32(foff); }
                    else if (fsz == 4) { emit2(0x89, 0x85); emit32(foff); }
                    else               { emit3(0x48, 0x89, 0x85); emit32(foff); }
                }
                fi++;
                if (!accept(',')) break;
            }
            expect('}', "expected '}'");
            return;
        }
        /* Массив */
        int idx = 0;
        Type elem = t; elem.arr_len = 0;
        int esz = type_elem_size(elem);
        while (cur()->kind != '}' && cur()->kind != TK_EOF && !had_error) {
            assign_expr();
            int eoff = loc_off + idx * esz;
            if (esz == 1)      { emit2(0x88, 0x85); emit32(eoff); }
            else if (esz == 2) { emit3(0x66, 0x89, 0x85); emit32(eoff); }
            else if (esz == 4) { emit2(0x89, 0x85); emit32(eoff); }
            else               { emit3(0x48, 0x89, 0x85); emit32(eoff); }
            idx++;
            if (!accept(',')) break;
        }
        expect('}', "expected '}'");
        return;
    }

    assign_expr();
    if (t.ptr == 0 && t.base == TY_STRUCT && type_elem_size(t) > 8) {
        emit3(0x48, 0x8D, 0x8D); emit32(loc_off); /* lea rcx, [rbp + loc_off] */
        emit_memcpy_rax_to_rcx(type_elem_size(t));
    } else {
        int vsz = type_elem_size(t);
        if (vsz == 1)      { emit2(0x88, 0x85); emit32(loc_off); }
        else if (vsz == 2) { emit3(0x66, 0x89, 0x85); emit32(loc_off); }
        else if (vsz == 4) { emit2(0x89, 0x85); emit32(loc_off); }
        else               { emit3(0x48, 0x89, 0x85); emit32(loc_off); }
    }
}

static Type primary_expr(void) {
    is_lvalue = 0;
    if (cur()->kind == TK_NUM) {
        int64_t v = cur()->val; tidx++;
        if (v >= -2147483648LL && v <= 2147483647LL) { emit3(0x48, 0xC7, 0xC0); emit32((int32_t)v); }
        else { emit2(0x48, 0xB8); emit64((uint64_t)v); }
        return (Type){ TY_LONG, 0, 0, 0, -1, 0 };
    }
    if (cur()->kind == TK_STR) {
        int off = (int)cur()->val; tidx++;
        emit_addr_global(off);
        return (Type){ TY_CHAR, 1, 0, 0, -1, 0 };
    }
    if (accept('(')) {
        if (is_type_tok_at(tidx)) {
            Type ct = parse_type();
            expect(')', "expected ')'");
            if (cur()->kind == '{') {
                /* Составной литерал (PxColor){r, g, b, a} */
                int loff = alloc_temp_local(type_total_size(ct));
                parse_init_into_local(ct, loff);
                emit_addr_local(loff);
                is_lvalue = 1;
                return ct;
            }
            Type t = unary_expr();
            if (is_lvalue) emit_load(t);
            is_lvalue = 0;
            return ct;
        }
        Type t = expr();
        expect(')', "expected ')'");
        return t;
    }
    if (cur()->kind == TK_IDENT) {
        char name[48]; tok_name(cur(), name, sizeof(name)); tidx++;
        int64_t eval = 0;
        if (find_enum(name, &eval)) {
            emit3(0x48, 0xC7, 0xC0); emit32((int32_t)eval);
            return (Type){ TY_INT, 0, 0, 0, -1, 0 };
        }
        int s = find_sym(name);
        if (s < 0 && cur()->kind != '(') {
            compile_error(cur()->line, "undeclared identifier");
            return (Type){ TY_INT, 0, 0, 0, -1, 0 };
        }
        if (s >= 0) {
            if (syms[s].kind == SYM_LOCAL) emit_addr_local(syms[s].offset);
            else if (syms[s].kind == SYM_GLOBAL) emit_addr_global(syms[s].offset);
            else if (syms[s].kind == SYM_FUNC) {
                /* Адрес функции через lea rax, [rip + disp32] */
                emit3(0x48, 0x8D, 0x05);
                add_fix(FIX_CALL, code_len, s);
                emit32(0);
                is_lvalue = 0;
                return syms[s].type;
            }
            if (syms[s].type.arr_len > 0) {
                Type pt = syms[s].type; pt.arr_len = 0; pt.ptr++;
                is_lvalue = 0;
                return pt;
            }
            is_lvalue = 1;
            return syms[s].type;
        }
        /* Необъявленная функция — создаём forward symbol */
        s = add_sym(name, SYM_FUNC, (Type){ TY_INT, 0, 0, 0, -1, 0 }, 0);
        emit3(0x48, 0x8D, 0x05);
        add_fix(FIX_CALL, code_len, s);
        emit32(0);
        is_lvalue = 0;
        return syms[s].type;
    }
    compile_error(cur()->line, "unexpected token in expression");
    tidx++;
    return (Type){ TY_INT, 0, 0, 0, -1, 0 };
}

static void emit_load_rsp_to_reg(int reg_idx, int rsp_off) {
    /* reg_idx: 0=rdi,1=rsi,2=rdx,3=rcx,4=r8,5=r9,6=rax */
    if (reg_idx == 4)      { emit4(0x4C, 0x8B, 0x84, 0x24); emit32(rsp_off); }
    else if (reg_idx == 5) { emit4(0x4C, 0x8B, 0x8C, 0x24); emit32(rsp_off); }
    else if (reg_idx == 6) { emit4(0x48, 0x8B, 0x84, 0x24); emit32(rsp_off); }
    else {
        uint8_t modrm = (reg_idx == 0) ? 0xBC : (reg_idx == 1) ? 0xB4 : (reg_idx == 2) ? 0x94 : 0x8C;
        emit4(0x48, 0x8B, modrm, 0x24); emit32(rsp_off);
    }
}

static void emit_func_call_from_rax_or_sym(int direct_sym, int arg_cnt, int arg_is_big[]) {
    (void)arg_is_big;
    int extra = (arg_cnt > 6) ? (arg_cnt - 6) : 0;
    if (extra == 0) {
        for (int a = arg_cnt - 1; a >= 0; a--) {
            if (a == 0) emit1(0x5F);
            else if (a == 1) emit1(0x5E);
            else if (a == 2) emit1(0x5A);
            else if (a == 3) emit1(0x59);
            else if (a == 4) emit2(0x41, 0x58);
            else if (a == 5) emit2(0x41, 0x59);
        }
    } else {
        for (int a = 0; a < 6; a++) emit_load_rsp_to_reg(a, (arg_cnt - 1 - a) * 8);
        for (int a = arg_cnt - 1, pushed = 0; a >= 6; a--, pushed++) {
            emit_load_rsp_to_reg(6, (arg_cnt - 1 - a + pushed) * 8);
            emit1(0x50);
        }
    }
    if (direct_sym >= 0 && syms[direct_sym].kind == SYM_BUILTIN) {
        emit3(0x48, 0x89, 0xF8);
        emit3(0x48, 0x89, 0xF7);
        emit3(0x48, 0x89, 0xD6);
        emit3(0x48, 0x89, 0xCA);
        emit2(0xCD, 0x80);
        return;
    }
    if (direct_sym >= 0) {
        emit1(0xE8);
        add_fix(FIX_CALL, code_len, direct_sym);
        emit32(0);
    } else {
        emit2(0x41, 0x5B);
        emit3(0x41, 0xFF, 0xD3);
    }
    if (extra > 0) {
        emit3(0x48, 0x81, 0xC4); emit32((arg_cnt + extra) * 8);
    }
}

static Type postfix_expr(void) {
    /* Оптимизация: прямой вызов по имени функции */
    int direct_sym = -1;
    if (cur()->kind == TK_IDENT && toks[tidx + 1].kind == '(') {
        char name[48]; tok_name(cur(), name, sizeof(name));
        int s = find_sym(name);
        if (s < 0) s = add_sym(name, SYM_FUNC, (Type){ TY_INT, 0, 0, 0, -1, 0 }, 0);
        if (syms[s].kind == SYM_FUNC || syms[s].kind == SYM_BUILTIN) direct_sym = s;
    }

    Type t;
    if (direct_sym >= 0) {
        t = syms[direct_sym].type;
        tidx++; /* съели имя */
        is_lvalue = 0;
    } else {
        t = primary_expr();
    }

    for (;;) {
        if (accept('(')) {
            int indirect = (direct_sym < 0);
            if (indirect) {
                if (is_lvalue) emit_load(t);
                emit1(0x50); /* push fn_ptr */
            }
            int arg_cnt = 0;
            int arg_big[16] = {0};
            if (cur()->kind != ')') {
                for (;;) {
                    Type at = assign_expr();
                    if (at.ptr == 0 && at.base == TY_STRUCT && type_elem_size(at) > 8) arg_big[arg_cnt] = 1;
                    emit1(0x50); /* push arg */
                    arg_cnt++;
                    if (!accept(',')) break;
                }
            }
            expect(')', "expected ')'");
            if (indirect) {
                int extra = (arg_cnt > 6) ? (arg_cnt - 6) : 0;
                /* Достаём fn_ptr, который лежит под всеми запушенными аргументами */
                emit4(0x4C, 0x8B, 0x9C, 0x24); emit32(arg_cnt * 8); /* mov r11, [rsp + arg_cnt*8] */

                if (extra == 0) {
                    for (int a = arg_cnt - 1; a >= 0; a--) {
                        if (a == 0) emit1(0x5F);      /* pop rdi */
                            else if (a == 1) emit1(0x5E); /* pop rsi */
                                else if (a == 2) emit1(0x5A); /* pop rdx */
                                    else if (a == 3) emit1(0x59); /* pop rcx */
                                        else if (a == 4) emit2(0x41, 0x58); /* pop r8 */
                                            else if (a == 5) emit2(0x41, 0x59); /* pop r9 */
                    }
                    emit4(0x48, 0x83, 0xC4, 0x08); /* add rsp, 8 (убираем fn_ptr со стека) */
                    emit3(0x41, 0xFF, 0xD3);       /* call r11 */
                } else {
                    /* Загружаем первые 6 аргументов в регистры со стека */
                    for (int a = 0; a < 6; a++) {
                        emit_load_rsp_to_reg(a, (arg_cnt - 1 - a) * 8);
                    }
                    /* Кладём аргументы >= 6 на вершину стека в обратном порядке */
                    for (int a = arg_cnt - 1, pushed = 0; a >= 6; a--, pushed++) {
                        emit_load_rsp_to_reg(6, (arg_cnt - 1 - a + pushed) * 8);
                        emit1(0x50); /* push rax */
                    }
                    emit3(0x41, 0xFF, 0xD3); /* call r11 */
                    /* Очищаем стек: extra аргументов + arg_cnt временных + 1 слот fn_ptr */
                    emit3(0x48, 0x81, 0xC4); emit32((arg_cnt + extra + 1) * 8);
                }
            } else {
                emit_func_call_from_rax_or_sym(direct_sym, arg_cnt, arg_big);
            }

            direct_sym = -1;
            is_lvalue = 0;
        } else if (accept('[')) {
            if (is_lvalue) emit_load(t);
            emit1(0x50);
            expr();
            expect(']', "expected ']'");
            Type elem = t;
            if (elem.ptr > 0) elem.ptr--;
            int esz = type_elem_size(elem);
            if (esz > 1) { emit3(0x48, 0x69, 0xC0); emit32(esz); }
            emit1(0x59);
            emit3(0x48, 0x01, 0xC8);
            t = elem;
            if (t.arr_len > 0) { t.arr_len = 0; is_lvalue = 0; }
            else is_lvalue = 1;
            direct_sym = -1;
        } else if (accept('.') || accept(TK_ARROW)) {
            int is_arrow = (toks[tidx - 1].kind == TK_ARROW);
            if (is_arrow && is_lvalue) emit_load(t);
            if (cur()->kind != TK_IDENT) { compile_error(cur()->line, "expected field name"); return t; }
            char fname[48]; tok_name(cur(), fname, sizeof(fname)); tidx++;
            if (t.base != TY_STRUCT || t.struct_id < 0) {
                compile_error(cur()->line, "not a struct");
                return t;
            }
            StructDef* sd = &structs[t.struct_id];
            Field* found = 0;
            for (int f = 0; f < sd->nfields; f++) {
                if (c_strcmp(sd->fields[f].name, fname) == 0) { found = &sd->fields[f]; break; }
            }
            if (!found) { compile_error(cur()->line, "unknown struct field"); return t; }
            if (found->offset != 0) { emit2(0x48, 0x05); emit32(found->offset); } /* add rax, offset */
            t = found->type;
            if (t.arr_len > 0) { t.arr_len = 0; t.ptr++; is_lvalue = 0; }
            else is_lvalue = 1;
            direct_sym = -1;
        } else if (accept(TK_INC) || accept(TK_DEC)) {
            int is_inc = (toks[tidx - 1].kind == TK_INC);
            if (!is_lvalue) { compile_error(cur()->line, "lvalue required"); return t; }
            emit1(0x50);
            emit_load(t);
            emit1(0x50);
            int step = 1;
            if (t.ptr > 0) { Type e = t; e.ptr--; step = type_elem_size(e); }
            if (is_inc) { emit2(0x48, 0x05); emit32(step); }
            else        { emit2(0x48, 0x2D); emit32(step); }
            emit1(0x5A); /* pop old */
            emit1(0x59); /* pop addr */
            int sz = type_elem_size(t);
            if (sz == 1) emit2(0x88, 0x01);
            else if (sz == 2) emit3(0x66, 0x89, 0x01);
            else if (sz == 4) emit2(0x89, 0x01);
            else emit3(0x48, 0x89, 0x01);
            emit3(0x48, 0x89, 0xD0);
            is_lvalue = 0;
            direct_sym = -1;
        } else break;
    }
    return t;
}

static Type unary_expr(void) {
    if (accept(TK_SIZEOF)) {
        expect('(', "expected '('");
        int sz = 8;
        if (is_type_tok_at(tidx)) {
            Type t = parse_type();
            sz = type_total_size(t);
        } else {
            int sc = code_len, sf = nfixes;
            Type t = expr();
            code_len = sc; nfixes = sf;
            sz = type_total_size(t);
        }
        expect(')', "expected ')'");
        emit3(0x48, 0xC7, 0xC0); emit32(sz);
        is_lvalue = 0;
        return (Type){ TY_INT, 0, 0, 0, -1, 0 };
    }
    if (accept(TK_INC) || accept(TK_DEC)) {
        int is_inc = (toks[tidx - 1].kind == TK_INC);
        Type t = unary_expr();
        if (!is_lvalue) { compile_error(cur()->line, "lvalue required"); return t; }
        emit1(0x50);
        emit_load(t);
        int step = 1;
        if (t.ptr > 0) { Type e = t; e.ptr--; step = type_elem_size(e); }
        if (is_inc) { emit2(0x48, 0x05); emit32(step); }
        else        { emit2(0x48, 0x2D); emit32(step); }
        emit_store(t);
        is_lvalue = 0;
        return t;
    }
    if (accept('-')) {
        Type t = unary_expr();
        if (is_lvalue) emit_load(t);
        emit3(0x48, 0xF7, 0xD8);
        is_lvalue = 0;
        return t;
    }
    if (accept('!')) {
        Type t = unary_expr();
        if (is_lvalue) emit_load(t);
        emit3(0x48, 0x85, 0xC0);
        emit3(0x0F, 0x94, 0xC0);
        emit4(0x48, 0x0F, 0xB6, 0xC0);
        is_lvalue = 0;
        return (Type){ TY_INT, 0, 0, 0, -1, 0 };
    }
    if (accept('~')) {
        Type t = unary_expr();
        if (is_lvalue) emit_load(t);
        emit3(0x48, 0xF7, 0xD0);
        is_lvalue = 0;
        return t;
    }
    if (accept('&')) {
        Type t = unary_expr();
        if (!is_lvalue) compile_error(cur()->line, "lvalue required for &");
        t.ptr++;
        is_lvalue = 0;
        return t;
    }
    if (accept('*')) {
        Type t = unary_expr();
        if (is_lvalue) emit_load(t);
        if (t.ptr > 0) t.ptr--;
        is_lvalue = 1;
        return t;
    }
    if (cur()->kind == '(' && is_type_tok_at(tidx + 1)) {
        tidx++;
        Type ct = parse_type();
        expect(')', "expected ')'");
        if (cur()->kind == '{') {
            int loff = alloc_temp_local(type_total_size(ct));
            parse_init_into_local(ct, loff);
            emit_addr_local(loff);
            is_lvalue = 1;
            return ct;
        }
        Type t = unary_expr();
        if (is_lvalue) emit_load(t);
        is_lvalue = 0;
        return ct;
    }
    return postfix_expr();
}

static Type rval_unary(void) {
    Type t = unary_expr();
    if (is_lvalue) { emit_load(t); is_lvalue = 0; }
    return t;
}

static Type mul_expr(void) {
    Type t = rval_unary();
    while (cur()->kind == '*' || cur()->kind == '/' || cur()->kind == '%') {
        int op = cur()->kind; tidx++;
        emit1(0x50);
        rval_unary();
        emit3(0x48, 0x89, 0xC1);
        emit1(0x58);
        if (op == '*') emit4(0x48, 0x0F, 0xAF, 0xC1);
        else {
            emit2(0x48, 0x99);
            emit3(0x48, 0xF7, 0xF9);
            if (op == '%') emit3(0x48, 0x89, 0xD0);
        }
    }
    return t;
}

static Type add_expr(void) {
    Type t = mul_expr();
    while (cur()->kind == '+' || cur()->kind == '-') {
        int op = cur()->kind; tidx++;
        emit1(0x50);
        Type r = mul_expr();
        if (t.ptr > 0 && r.ptr == 0) {
            Type elem = t; elem.ptr--;
            int esz = type_elem_size(elem);
            if (esz > 1) { emit3(0x48, 0x69, 0xC0); emit32(esz); }
        }
        emit3(0x48, 0x89, 0xC1);
        emit1(0x58);
        if (op == '+') emit3(0x48, 0x01, 0xC8);
        else           emit3(0x48, 0x29, 0xC8);
    }
    return t;
}

static Type shift_expr(void) {
    Type t = add_expr();
    while (cur()->kind == TK_SHL || cur()->kind == TK_SHR) {
        int op = cur()->kind; tidx++;
        emit1(0x50);
        add_expr();
        emit3(0x48, 0x89, 0xC1);
        emit1(0x58);
        if (op == TK_SHL) emit3(0x48, 0xD3, 0xE0);
        else              emit3(0x48, 0xD3, 0xF8);
    }
    return t;
}

static Type rel_expr(void) {
    Type t = shift_expr();
    while (cur()->kind == '<' || cur()->kind == '>' || cur()->kind == TK_LE || cur()->kind == TK_GE) {
        int op = cur()->kind; tidx++;
        emit1(0x50);
        shift_expr();
        emit3(0x48, 0x89, 0xC1);
        emit1(0x58);
        emit3(0x48, 0x39, 0xC8);
        if (op == '<')        emit3(0x0F, 0x9C, 0xC0);
        else if (op == '>')   emit3(0x0F, 0x9F, 0xC0);
        else if (op == TK_LE) emit3(0x0F, 0x9E, 0xC0);
        else                  emit3(0x0F, 0x9D, 0xC0);
        emit4(0x48, 0x0F, 0xB6, 0xC0);
        t = (Type){ TY_INT, 0, 0, 0, -1, 0 };
    }
    return t;
}

static Type eq_expr(void) {
    Type t = rel_expr();
    while (cur()->kind == TK_EQ || cur()->kind == TK_NE) {
        int op = cur()->kind; tidx++;
        emit1(0x50);
        rel_expr();
        emit3(0x48, 0x89, 0xC1);
        emit1(0x58);
        emit3(0x48, 0x39, 0xC8);
        if (op == TK_EQ) emit3(0x0F, 0x94, 0xC0);
        else             emit3(0x0F, 0x95, 0xC0);
        emit4(0x48, 0x0F, 0xB6, 0xC0);
        t = (Type){ TY_INT, 0, 0, 0, -1, 0 };
    }
    return t;
}

static Type bitand_expr(void) {
    Type t = eq_expr();
    while (accept('&')) { emit1(0x50); eq_expr(); emit1(0x59); emit3(0x48, 0x21, 0xC8); }
    return t;
}
static Type bitxor_expr(void) {
    Type t = bitand_expr();
    while (accept('^')) { emit1(0x50); bitand_expr(); emit1(0x59); emit3(0x48, 0x31, 0xC8); }
    return t;
}
static Type bitor_expr(void) {
    Type t = bitxor_expr();
    while (accept('|')) { emit1(0x50); bitxor_expr(); emit1(0x59); emit3(0x48, 0x09, 0xC8); }
    return t;
}

static Type logand_expr(void) {
    Type t = bitor_expr();
    while (accept(TK_AND)) {
        int p1 = emit_jz();
        bitor_expr();
        int p2 = emit_jz();
        emit3(0x48, 0xC7, 0xC0); emit32(1);
        int pe = emit_jmp();
        patch32(p1, code_len - (p1 + 4));
        patch32(p2, code_len - (p2 + 4));
        emit3(0x48, 0x31, 0xC0);
        patch32(pe, code_len - (pe + 4));
        t = (Type){ TY_INT, 0, 0, 0, -1, 0 };
    }
    return t;
}

static Type logor_expr(void) {
    Type t = logand_expr();
    while (accept(TK_OR)) {
        int p1 = emit_jnz();
        logand_expr();
        int p2 = emit_jnz();
        emit3(0x48, 0x31, 0xC0);
        int pe = emit_jmp();
        patch32(p1, code_len - (p1 + 4));
        patch32(p2, code_len - (p2 + 4));
        emit3(0x48, 0xC7, 0xC0); emit32(1);
        patch32(pe, code_len - (pe + 4));
        t = (Type){ TY_INT, 0, 0, 0, -1, 0 };
    }
    return t;
}

static Type cond_expr(void) {
    Type t = logor_expr();
    if (accept('?')) {
        int p_false = emit_jz();
        Type t1 = expr();
        int p_end = emit_jmp();
        expect(':', "expected ':'");
        patch32(p_false, code_len - (p_false + 4));
        cond_expr();
        patch32(p_end, code_len - (p_end + 4));
        return t1;
    }
    return t;
}

static Type assign_expr(void) {
    int save_tidx = tidx, save_code = code_len, save_fix = nfixes;
    Type lt = unary_expr();
    int op = cur()->kind;
    if (op == '=' || op == TK_ADDEQ || op == TK_SUBEQ || op == TK_MULEQ || op == TK_DIVEQ) {
        if (!is_lvalue) { compile_error(cur()->line, "lvalue required for assignment"); return lt; }
        tidx++;
        emit1(0x50); /* push addr */
        if (op == '=') {
            assign_expr();
        } else {
            emit_load(lt);
            emit1(0x50);
            assign_expr();
            emit3(0x48, 0x89, 0xC1);
            emit1(0x58);
            if (op == TK_ADDEQ) emit3(0x48, 0x01, 0xC8);
            else if (op == TK_SUBEQ) emit3(0x48, 0x29, 0xC8);
            else if (op == TK_MULEQ) emit4(0x48, 0x0F, 0xAF, 0xC1);
            else { emit2(0x48, 0x99); emit3(0x48, 0xF7, 0xF9); }
        }
        emit_store(lt);
        is_lvalue = 0;
        return lt;
    }
    tidx = save_tidx; code_len = save_code; nfixes = save_fix;
    return cond_expr();
}

static Type expr(void) {
    Type t = assign_expr();
    while (accept(',')) t = assign_expr();
    return t;
}

/* ---------------- Операторы ---------------- */
static void stmt(void);

static void parse_local_decl(void) {
    Type base_t = parse_type();
    for (;;) {
        Type t = base_t;
        while (accept('*')) t.ptr++;
        if (cur()->kind != TK_IDENT) { compile_error(cur()->line, "expected variable name"); return; }
        char name[48]; tok_name(cur(), name, sizeof(name)); tidx++;
        if (accept('[')) {
            if (cur()->kind != TK_NUM) { compile_error(cur()->line, "expected array size"); return; }
            t.arr_len = (int)cur()->val; tidx++;
            expect(']', "expected ']'");
        }
        int sz = type_total_size(t);
        sz = (sz + 7) & ~7;
        if (sz < 8) sz = 8;
        stack_off -= sz;
        int s = add_sym(name, SYM_LOCAL, t, stack_off);
        if (accept('=')) parse_init_into_local(t, syms[s].offset);
        if (!accept(',')) break;
    }
    expect(';', "expected ';'");
}

static void stmt(void) {
    if (had_error) return;
    if (accept('{')) {
        int saved_syms = nsyms;
        while (cur()->kind != '}' && cur()->kind != TK_EOF && !had_error) {
            if (is_type_tok_at(tidx)) parse_local_decl();
            else stmt();
        }
        nsyms = saved_syms;
        expect('}', "expected '}'");
        return;
    }
    if (accept(TK_ASM)) {
        /* Встроенный syscall3 */
        while (cur()->kind != ';' && cur()->kind != TK_EOF) tidx++;
        expect(';', "expected ';'");
        emit3(0x48, 0x8B, 0x45); emit1((uint8_t)(-8 & 0xFF));  /* rax = n */
        emit3(0x48, 0x8B, 0x7D); emit1((uint8_t)(-16 & 0xFF)); /* rdi = a1 */
        emit3(0x48, 0x8B, 0x75); emit1((uint8_t)(-24 & 0xFF)); /* rsi = a2 */
        emit3(0x48, 0x8B, 0x55); emit1((uint8_t)(-32 & 0xFF)); /* rdx = a3 */
        emit2(0xCD, 0x80);
        if (func_ret_cnt < 64) func_ret_patch[func_ret_cnt++] = emit_jmp();
        return;
    }
    if (accept(TK_IF)) {
        expect('(', "expected '('"); expr(); expect(')', "expected ')'");
        int p_else = emit_jz();
        stmt();
        if (accept(TK_ELSE)) {
            int p_end = emit_jmp();
            patch32(p_else, code_len - (p_else + 4));
            stmt();
            patch32(p_end, code_len - (p_end + 4));
        } else patch32(p_else, code_len - (p_else + 4));
        return;
    }
    if (accept(TK_WHILE)) {
        int l = loop_depth++; loop_brk_cnt[l] = 0;
        int start = code_len; loop_cont_target[l] = start;
        expect('(', "expected '('"); expr(); expect(')', "expected ')'");
        int p_exit = emit_jz();
        stmt();
        int p_back = emit_jmp();
        patch32(p_back, start - (p_back + 4));
        patch32(p_exit, code_len - (p_exit + 4));
        for (int i = 0; i < loop_brk_cnt[l]; i++) patch32(loop_brk[l][i], code_len - (loop_brk[l][i] + 4));
        loop_depth--;
        return;
    }
    if (accept(TK_FOR)) {
        int saved_syms = nsyms;
        expect('(', "expected '('");
        if (!accept(';')) {
            if (is_type_tok_at(tidx)) parse_local_decl();
            else { expr(); expect(';', "expected ';'"); }
        }
        int cond_pos = code_len, p_exit = -1;
        if (!accept(';')) { expr(); p_exit = emit_jz(); expect(';', "expected ';'"); }
        int p_body = emit_jmp();
        int step_pos = code_len;
        if (cur()->kind != ')') expr();
        int p_cond = emit_jmp(); patch32(p_cond, cond_pos - (p_cond + 4));
        expect(')', "expected ')'");
        patch32(p_body, code_len - (p_body + 4));
        int l = loop_depth++; loop_brk_cnt[l] = 0; loop_cont_target[l] = step_pos;
        stmt();
        int p_step = emit_jmp(); patch32(p_step, step_pos - (p_step + 4));
        if (p_exit >= 0) patch32(p_exit, code_len - (p_exit + 4));
        for (int i = 0; i < loop_brk_cnt[l]; i++) patch32(loop_brk[l][i], code_len - (loop_brk[l][i] + 4));
        loop_depth--;
        nsyms = saved_syms;
        return;
    }
    if (accept(TK_BREAK)) {
        expect(';', "expected ';'");
        if (loop_depth > 0) {
            int l = loop_depth - 1;
            if (loop_brk_cnt[l] < 32) loop_brk[l][loop_brk_cnt[l]++] = emit_jmp();
        }
        return;
    }
    if (accept(TK_CONTINUE)) {
        expect(';', "expected ';'");
        if (loop_depth > 0) {
            int p = emit_jmp(); patch32(p, loop_cont_target[loop_depth - 1] - (p + 4));
        }
        return;
    }
    if (accept(TK_RETURN)) {
        if (!accept(';')) { expr(); expect(';', "expected ';'"); }
        if (func_ret_cnt < 64) func_ret_patch[func_ret_cnt++] = emit_jmp();
        return;
    }
    if (accept(';')) return;
    expr();
    expect(';', "expected ';'");
}

/* ---------------- Верхний уровень ---------------- */
static void parse_top_level(void) {
    while (cur()->kind != TK_EOF && !had_error) {
        if (accept(TK_TYPEDEF)) {
            Type t = parse_type();
            if (cur()->kind == TK_IDENT) {
                char tdname[48]; tok_name(cur(), tdname, sizeof(tdname)); tidx++;
                if (ntypedefs < 128) {
                    c_strcpy(typedefs[ntypedefs].name, tdname, 48);
                    typedefs[ntypedefs].type = t;
                    ntypedefs++;
                }
            }
            expect(';', "expected ';'");
            continue;
        }
        Type t = parse_type();
        if (accept(';')) continue; /* struct Name { ... }; или enum { ... }; */
        if (cur()->kind != TK_IDENT) { compile_error(cur()->line, "expected identifier"); return; }
        char name[48]; tok_name(cur(), name, sizeof(name)); tidx++;

        if (accept('(')) {
            int s = find_sym(name);
            if (s < 0) s = add_sym(name, SYM_FUNC, t, code_len);

            int saved_syms = nsyms;
            stack_off = 0;
            int p_cnt = 0;
            int p_syms[16];

            if (cur()->kind != ')' && !(cur()->kind == TK_VOID && toks[tidx + 1].kind == ')')) {
                for (;;) {
                    Type pt = parse_type();
                    char pname[48] = {0};
                    if (accept('(')) {
                        accept('*');
                        if (cur()->kind == TK_IDENT) { tok_name(cur(), pname, sizeof(pname)); tidx++; }
                        expect(')', "expected ')'");
                        if (accept('(')) {
                            int dep = 1;
                            while (cur()->kind != TK_EOF && dep > 0) {
                                if (cur()->kind == '(') dep++;
                                else if (cur()->kind == ')') dep--;
                                tidx++;
                            }
                        }
                        pt.ptr = 1; pt.is_fn_ptr = 1;
                    } else if (cur()->kind == TK_IDENT) {
                        tok_name(cur(), pname, sizeof(pname)); tidx++;
                        if (accept('[')) {
                            if (cur()->kind == TK_NUM) tidx++;
                            expect(']', "expected ']'");
                            pt.ptr++;
                        }
                    }
                    if (p_cnt < 6) { stack_off -= 8; if (p_cnt < 16) p_syms[p_cnt++] = add_sym(pname, SYM_LOCAL, pt, stack_off); }
                    else { if (p_cnt < 16) p_syms[p_cnt] = add_sym(pname, SYM_LOCAL, pt, 16 + (p_cnt - 6) * 8); p_cnt++; }
                    if (!accept(',')) break;
                }
            } else if (cur()->kind == TK_VOID) tidx++;
            expect(')', "expected ')'");

            if (accept(';')) { nsyms = saved_syms; continue; }

            syms[s].defined = 1;
            syms[s].offset = code_len;
            func_ret_cnt = 0;
            cur_func_ret_type = t;

            emit1(0x55);
            emit3(0x48, 0x89, 0xE5);
            emit3(0x48, 0x81, 0xEC);
            int frame_patch = code_len;
            emit32(0);

            for (int i = 0; i < p_cnt && i < 6; i++) {
                int off = syms[p_syms[i]].offset;
                if (i == 0)      { emit3(0x48, 0x89, 0xBD); emit32(off); }
                else if (i == 1) { emit3(0x48, 0x89, 0xB5); emit32(off); }
                else if (i == 2) { emit3(0x48, 0x89, 0x95); emit32(off); }
                else if (i == 3) { emit3(0x48, 0x89, 0x8D); emit32(off); }
                else if (i == 4) { emit3(0x4C, 0x89, 0x85); emit32(off); }
                else if (i == 5) { emit3(0x4C, 0x89, 0x8D); emit32(off); }
            }

            stmt();

            int frame_sz = (-stack_off + 15) & ~15;
            if (frame_sz < 16) frame_sz = 16;
            patch32(frame_patch, frame_sz);

            for (int i = 0; i < func_ret_cnt; i++) patch32(func_ret_patch[i], code_len - (func_ret_patch[i] + 4));
            emit2(0xC9, 0xC3);

            nsyms = saved_syms;
        } else {
            if (accept('[')) {
                if (cur()->kind != TK_NUM) { compile_error(cur()->line, "expected array size"); return; }
                t.arr_len = (int)cur()->val; tidx++;
                expect(']', "expected ']'");
            }
            int sz = type_total_size(t);
            data_len = (data_len + 7) & ~7;
            int doff = data_len;
            for (int i = 0; i < sz && data_len < DATA_MAX; i++) data_sec[data_len++] = 0;
            add_sym(name, SYM_GLOBAL, t, doff);
            if (accept('=')) {
                if (cur()->kind == TK_NUM) {
                    int64_t v = cur()->val; tidx++;
                    for (int b = 0; b < sz && b < 8; b++) data_sec[doff + b] = (uint8_t)((v >> (b * 8)) & 0xFF);
                }
            }
            expect(';', "expected ';'");
        }
    }
}

static int compile_source(const char* user_src, int user_len, uint8_t* out_plx, int out_max) {
    pp_len = 0; text_pool_len = 0; ntoks = 0; code_len = 0; data_len = 0;
    nsyms = 0; nstructs = 0; ntypedefs = 0; nenums = 0; nmacros = 0; nincluded = 0;
    nfixes = 0; had_error = 0;

    for (int i = 0; i < 16; i++) emit1(0);

    int entry_off = code_len;
    emit1(0x5F); /* pop rdi */
    emit1(0x5E); /* pop rsi */
    int main_sym = add_sym("main", SYM_FUNC, (Type){ TY_INT, 0, 0, 0, -1, 0 }, 0);
    emit1(0xE8);
    add_fix(FIX_CALL, code_len, main_sym);
    emit32(0);
    emit3(0x48, 0x89, 0xC7);
    emit2(0x31, 0xC0);
    emit2(0xCD, 0x80);

    pp_process(user_src, user_len, "main.c");
    lex_str(pp_buf, pp_len, 1);
    toks[ntoks] = (Token){ 0, 0, TK_EOF, 0, 0 };
    tidx = 0;

    parse_top_level();
    if (had_error) return -1;

    if (!syms[main_sym].defined) {
        out_str("cc error: 'main' function not found\n");
        return -1;
    }

    while (code_len & 15) emit1(0);
    int data_base = code_len;

    for (int i = 0; i < nfixes; i++) {
        Fixup* f = &fixes[i];
        if (f->kind == FIX_CALL) {
            Sym* s = &syms[f->target];
            if (!s->defined) {
                out_str("cc error: undefined function '");
                out_str(s->name);
                out_str("'\n");
                return -1;
            }
            patch32(f->code_off, s->offset - (f->code_off + 4));
        } else if (f->kind == FIX_DATA) {
            int target_off = data_base + f->target;
            patch32(f->code_off, target_off - (f->code_off + 4));
        }
    }

    int total_size = data_base + data_len;
    if (total_size > out_max) {
        out_str("cc error: output binary too large\n");
        return -1;
    }

    for (int i = 0; i < data_base; i++) out_plx[i] = code[i];
    for (int i = 0; i < data_len; i++) out_plx[data_base + i] = data_sec[i];

    out_plx[0] = 'P'; out_plx[1] = 'L'; out_plx[2] = 'X'; out_plx[3] = '0';
    uint32_t e = (uint32_t)entry_off;
    uint32_t m = (uint32_t)total_size;
    for (int i = 0; i < 4; i++) out_plx[4 + i] = (uint8_t)((e >> (i * 8)) & 0xFF);
    for (int i = 0; i < 4; i++) out_plx[8 + i] = (uint8_t)((m >> (i * 8)) & 0xFF);
    for (int i = 0; i < 4; i++) out_plx[12 + i] = 0;

    return total_size;
}

int main(int argc, char** argv) {
    if (argc < 2) {
        out_str("Usage: cc <source.c> [output]\n");
        return 1;
    }

    const char* src_path = argv[1];
    char out_path[256];
    if (argc >= 3) {
        c_strcpy(out_path, argv[2], sizeof(out_path));
    } else {
        c_strcpy(out_path, src_path, sizeof(out_path));
        int l = c_strlen(out_path);
        if (l > 2 && out_path[l - 2] == '.' && out_path[l - 1] == 'c') out_path[l - 2] = '\0';
    }

    static char user_in[SRC_MAX];
    static uint8_t plx_out[OUT_MAX];

#ifdef HOST_TEST
    FILE* f = fopen(src_path, "rb");
    if (!f) { perror("fopen"); return 1; }
    int n = (int)fread(user_in, 1, SRC_MAX - 1, f);
    fclose(f);
#else
    int n = fs_read(src_path, user_in, SRC_MAX - 1);
    if (n < 0) {
        out_str("cc: cannot read source file\n");
        return 1;
    }
#endif

    int plx_len = compile_source(user_in, n, plx_out, OUT_MAX);
    if (plx_len < 0) return 1;

#ifdef HOST_TEST
    FILE* fo = fopen(out_path, "wb");
    if (!fo) { perror("fopen out"); return 1; }
    fwrite(plx_out, 1, (size_t)plx_len, fo);
    fclose(fo);
#else
    if (fs_write(out_path, plx_out, (uint64_t)plx_len) != 0) {
        out_str("cc: failed to write output binary\n");
        return 1;
    }
#endif

    char szbuf[16];
    c_int_to_str(plx_len, szbuf);
    out_str("Compiled OK -> ");
    out_str(out_path);
    out_str(" (");
    out_str(szbuf);
    out_str(" bytes)\n");
    return 0;
}
