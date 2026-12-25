#pragma once

#include "../../include/uapi/syscall.h"
#include "../../include/uapi/gfx.h"
#include "../../include/uapi/mm.h"

namespace PillarixSys {

using PxGfxArgs         = px_gfx_args_t;
using PxRoundRectArgs   = px_round_rect_args_t;
using PxTextArgs        = px_text_args_t;
using PxVirglUploadArgs = px_virgl_upload_args_t;
using PxVirglBlitArgs   = px_virgl_blit_args_t;

inline int64_t syscall3(uint64_t n, uint64_t a1, uint64_t a2, uint64_t a3) {
    return px_syscall3(n, a1, a2, a3);
}

inline int waitInput(uint64_t timeoutMs) {
    return static_cast<int>(syscall3(SYS_WAIT_INPUT, timeoutMs, 0, 0));
}

inline int setPriority(int tid, int prio) {
    return static_cast<int>(syscall3(SYS_SET_PRIORITY,
                                     static_cast<uint64_t>(tid),
                                     static_cast<uint64_t>(prio),
                                     0));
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
    px_screen_info_t si{1920, 1080, 1920 * 4, 32};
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
    PxTextArgs args{reinterpret_cast<uint64_t>(text), x, y, r, g, b, a, 0};
    syscall3(SYS_DRAW_TEXT, reinterpret_cast<uint64_t>(&args), 0, 0);
}

} // namespace PillarixSys
