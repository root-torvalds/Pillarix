#pragma once
#include <stdint.h>
#include <stdbool.h>

extern int32_t g_de_screen_w;
extern int32_t g_de_screen_h;
#define SCREEN_W g_de_screen_w
#define SCREEN_H g_de_screen_h

#define DE_MAX_WINDOWS   16
#define DE_MAX_WORKSPACES 4
#define DE_MAX_BTNS      24
#define DE_MAX_CMDS      96
#define DE_MAX_APPS      12
#define DE_MAX_FILES     64

typedef struct {
    uint8_t r, g, b, a;
} DeColor;

#define DE_RGB(r, g, b)     ((DeColor){(uint8_t)(r), (uint8_t)(g), (uint8_t)(b), 255})
#define DE_RGBA(r, g, b, a) ((DeColor){(uint8_t)(r), (uint8_t)(g), (uint8_t)(b), (uint8_t)(a)})

typedef struct {
    int32_t x, y, w, h;
} DeRect;

static inline bool de_pt_in_rect(int32_t px, int32_t py, DeRect r) {
    return px >= r.x && px < (r.x + r.w) && py >= r.y && py < (r.y + r.h);
}

static inline int32_t de_clamp(int32_t v, int32_t lo, int32_t hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static inline int de_strlen(const char* s) {
    if (!s) return 0;
    int n = 0;
    while (s[n]) n++;
    return n;
}

static inline void de_strcpy(char* dst, const char* src, int max) {
    if (!dst || max <= 0) return;
    int i = 0;
    if (src) {
        while (src[i] && i < max - 1) {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = '\0';
}

static inline void de_strcat(char* dst, const char* src, int max) {
    int d = de_strlen(dst);
    int i = 0;
    if (!src) return;
    while (src[i] && d < max - 1) {
        dst[d++] = src[i++];
    }
    dst[d] = '\0';
}

static inline int de_strcmp(const char* a, const char* b) {
    int i = 0;
    while (a[i] && b[i]) {
        if (a[i] != b[i]) return (unsigned char)a[i] - (unsigned char)b[i];
        i++;
    }
    return (unsigned char)a[i] - (unsigned char)b[i];
}

static inline bool de_str_contains_ci(const char* haystack, const char* needle) {
    if (!needle || !needle[0]) return true;
    if (!haystack) return false;
    for (int i = 0; haystack[i]; i++) {
        int j = 0;
        while (needle[j] && haystack[i + j]) {
            char a = haystack[i + j];
            char b = needle[j];
            if (a >= 'A' && a <= 'Z') a += 32;
            if (b >= 'A' && b <= 'Z') b += 32;
            if (a != b) break;
            j++;
        }
        if (!needle[j]) return true;
    }
    return false;
}

static inline bool de_ends_with(const char* s, const char* suffix) {
    int sl = de_strlen(s);
    int fl = de_strlen(suffix);
    if (fl > sl) return false;
    return de_strcmp(s + (sl - fl), suffix) == 0;
}

static inline void de_itoa(int64_t val, char* out) {
    char tmp[24];
    int t = 0, n = 0;
    if (val == 0) { out[0] = '0'; out[1] = '\0'; return; }
    if (val < 0) { out[n++] = '-'; val = -val; }
    while (val > 0) { tmp[t++] = (char)('0' + (val % 10)); val /= 10; }
    while (t > 0) out[n++] = tmp[--t];
    out[n] = '\0';
}
