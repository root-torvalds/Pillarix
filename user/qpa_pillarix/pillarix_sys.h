#pragma once
#include <cstdint>

namespace PillarixSys {

static constexpr uint64_t SYS_MAP_FB        = 33;
static constexpr uint64_t SYS_SHM_ALLOC     = 35;
static constexpr uint64_t SYS_SHM_MAP       = 36;
static constexpr uint64_t SYS_FB_FLUSH_RECT = 39;
static constexpr uint64_t SYS_SCREEN_INFO   = 41;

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

} // namespace PillarixSys
