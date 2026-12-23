#pragma once
#include <cstdint>

namespace PillarixSys {

static constexpr uint64_t SYS_DRAW_RECT       = 4;
static constexpr uint64_t SYS_DRAW_LINE       = 5;
static constexpr uint64_t SYS_DRAW_TEXT       = 8;
static constexpr uint64_t SYS_DRAW_ROUND_RECT = 11;
static constexpr uint64_t SYS_FILL_ROUND_RECT = 16;
static constexpr uint64_t SYS_MAP_FB          = 33;
static constexpr uint64_t SYS_SHM_ALLOC       = 35;
static constexpr uint64_t SYS_SHM_MAP         = 36;
static constexpr uint64_t SYS_FB_FLUSH_RECT   = 39;
static constexpr uint64_t SYS_SCREEN_INFO     = 41;
static constexpr uint64_t SYS_VIRGL_STATUS    = 63;
static constexpr uint64_t SYS_VIRGL_UPLOAD    = 64;
static constexpr uint64_t SYS_VIRGL_BLIT      = 65;
static constexpr uint64_t SYS_VIRGL_FLUSH     = 66;

struct __attribute__((packed)) PxGfxArgs {
    uint32_t a, b, c, d;
    uint8_t r, g, bl, al;
};

struct __attribute__((packed)) PxRoundRectArgs {
    uint32_t x, y, w, h;
    uint32_t xRadius, yRadius, mode;
    uint8_t r, g, b, a;
};

struct __attribute__((packed)) PxTextArgs {
    uint64_t text;
    uint32_t x, y;
    uint8_t r, g, b, a;
};

struct __attribute__((packed)) PxVirglUploadArgs {
    uint32_t surface_id;
    uint32_t tex_w;
    uint32_t tex_h;
    uint32_t dx;
    uint32_t dy;
    uint32_t dw;
    uint32_t dh;
    uint32_t stride_px;
    uint64_t pixels;
};

struct __attribute__((packed)) PxVirglBlitArgs {
    uint32_t surface_id;
    int32_t sx, sy, sw, sh;
    int32_t dx, dy, dw, dh;
};

inline int64_t syscall3(uint64_t n, uint64_t a1, uint64_t a2, uint64_t a3) {
    int64_t ret;
    uint64_t d1, d2, d3;
    __asm__ volatile("int $0x80"
        : "=a"(ret), "=D"(d1), "=S"(d2), "=d"(d3)
        : "a"(n), "1"(a1), "2"(a2), "3"(a3)
        : "rcx", "r8", "r9", "r10", "r11", "memory");
    return ret;
}

inline int shmAlloc(uint64_t size) {
    return static_cast<int>(syscall3(SYS_SHM_ALLOC, size, 0, 0));
}

inline void* shmMap(int id) {
    return reinterpret_cast<void*>(syscall3(SYS_SHM_MAP, static_cast<uint64_t>(id), 0, 0));
}

inline uint32_t* mapFramebuffer() {
    return reinterpret_cast<uint32_t*>(syscall3(SYS_MAP_FB, 0, 0, 0));
}

inline void fbFlushRect(uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    syscall3(SYS_FB_FLUSH_RECT,
             (static_cast<uint64_t>(x) << 32) | y,
             (static_cast<uint64_t>(w) << 32) | h,
             0);
}

inline bool screenInfo(int& w, int& h) {
    struct { uint32_t width, height, pitch, bpp; } si{1920, 1080, 1920 * 4, 32};
    if (syscall3(SYS_SCREEN_INFO, reinterpret_cast<uint64_t>(&si), 0, 0) == 0 && si.width > 0 && si.height > 0) {
        w = static_cast<int>(si.width);
        h = static_cast<int>(si.height);
        return true;
    }
    w = 1920; h = 1080;
    return false;
}

inline bool virglActive() {
    return syscall3(SYS_VIRGL_STATUS, 0, 0, 0) > 0;
}

inline int virglUploadSurface(uint32_t surfaceId, uint32_t texW, uint32_t texH,
                              uint32_t dx, uint32_t dy, uint32_t dw, uint32_t dh,
                              const void* pixels, uint32_t stridePx) {
    PxVirglUploadArgs a{surfaceId, texW, texH, dx, dy, dw, dh, stridePx,
                        reinterpret_cast<uint64_t>(pixels)};
    return static_cast<int>(syscall3(SYS_VIRGL_UPLOAD, reinterpret_cast<uint64_t>(&a), 0, 0));
}

inline int virglDestroySurface(uint32_t surfaceId) {
    PxVirglUploadArgs a{surfaceId, 0, 0, 0, 0, 0, 0, 0, 0};
    return static_cast<int>(syscall3(SYS_VIRGL_UPLOAD, reinterpret_cast<uint64_t>(&a), 0, 0));
}

inline int virglBlitSurface(uint32_t surfaceId,
                            int32_t sx, int32_t sy, int32_t sw, int32_t sh,
                            int32_t dx, int32_t dy, int32_t dw, int32_t dh) {
    PxVirglBlitArgs a{surfaceId, sx, sy, sw, sh, dx, dy, dw, dh};
    return static_cast<int>(syscall3(SYS_VIRGL_BLIT, reinterpret_cast<uint64_t>(&a), 0, 0));
}

inline int virglFlushRect(uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    return static_cast<int>(syscall3(SYS_VIRGL_FLUSH,
                                     (static_cast<uint64_t>(x) << 32) | y,
                                     (static_cast<uint64_t>(w) << 32) | h,
                                     0));
}

inline void virglDrawRect(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                          uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    PxGfxArgs args{x, y, w, h, r, g, b, a};
    syscall3(SYS_DRAW_RECT, reinterpret_cast<uint64_t>(&args), 0, 0);
}

inline void virglDrawLine(int32_t x1, int32_t y1, int32_t x2, int32_t y2,
                          uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    PxGfxArgs args{static_cast<uint32_t>(x1), static_cast<uint32_t>(y1),
                   static_cast<uint32_t>(x2), static_cast<uint32_t>(y2), r, g, b, a};
    syscall3(SYS_DRAW_LINE, reinterpret_cast<uint64_t>(&args), 0, 0);
}

inline void virglFillRoundRect(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                               uint32_t rad, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    PxRoundRectArgs args{x, y, w, h, rad, rad, 0, r, g, b, a};
    syscall3(SYS_FILL_ROUND_RECT, reinterpret_cast<uint64_t>(&args), 0, 0);
}

inline void virglDrawRoundRect(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                               uint32_t rad, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    PxRoundRectArgs args{x, y, w, h, rad, rad, 0, r, g, b, a};
    syscall3(SYS_DRAW_ROUND_RECT, reinterpret_cast<uint64_t>(&args), 0, 0);
}

inline void virglDrawText(const char* text, uint32_t x, uint32_t y,
                          uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    PxTextArgs args{reinterpret_cast<uint64_t>(text), x, y, r, g, b, a};
    syscall3(SYS_DRAW_TEXT, reinterpret_cast<uint64_t>(&args), 0, 0);
}

} // namespace PillarixSys
