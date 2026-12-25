#pragma once
#include "../include/uapi/types.h"
#include "../include/uapi/syscall.h"
#include "../include/uapi/proc.h"
#include "../include/uapi/mm.h"
#include "../include/uapi/ipc.h"
#include "../include/uapi/gfx.h"

#define MOUSE_LEFT   1
#define MOUSE_RIGHT  2
#define MOUSE_MIDDLE 4
#define QT_ABSOLUTE_SIZE 0
#define QT_RELATIVE_SIZE 1

#define PX_ICON(icon_name) \
    __attribute__((section(".plx_icon"), used, aligned(1))) \
    static const struct { char magic[4]; char name[28]; } _px_icon_meta = { {'I','C','O','N'}, icon_name }

typedef px_gfx_args_t PxGfxArgs;

typedef struct __attribute__((packed)) {
    uint32_t x;
    uint32_t y;
    uint32_t buttons;
} PxMouse;

typedef struct __attribute__((packed)) {
    uint32_t x;
    uint32_t y;
    uint32_t buttons;
    int32_t  wheel;
    uint32_t left_clicks;
} PxMouseEx;

typedef struct __attribute__((packed)) {
    uint32_t type;
    uint32_t buttons;
    int32_t  x;
    int32_t  y;
    int32_t  wheel;
    uint32_t tick;
} PxMouseEv;

typedef px_text_args_t PxTextArgs;

typedef px_round_rect_args_t PxRoundRectArgs;

typedef px_arc_args_t PxArcArgs;

typedef struct __attribute__((packed)) {
    char    name[256];
    uint8_t file_type;
} PxDirEntry;

typedef px_cpu_info_t PxCpuInfo;

typedef struct {
    int id;
    int cpu_id;
    int is_user;
    int state;
    uint64_t rsp, kstack_top, user_mem_base, user_mem_size, exit_code, ticks_used;
    char name[32];
} PxTaskInfo;

static inline int64_t syscall3(uint64_t n, uint64_t a1, uint64_t a2, uint64_t a3) {
    return px_syscall3(n, a1, a2, a3);
}

static inline void sys_exit(int code) { syscall3(SYS_EXIT, (uint64_t)code, 0, 0); }
static inline void sys_write(const char* s, uint64_t len) { syscall3(SYS_WRITE, (uint64_t)s, len, 0); }
static inline char sys_getkey(void) { return (char)syscall3(SYS_GETKEY, 0, 0, 0); }
static inline void sys_clear(void) { syscall3(SYS_CLEAR, 0, 0, 0); }

static inline uint32_t get_mouse(PxMouse* m) { return (uint32_t)syscall3(SYS_GET_MOUSE, (uint64_t)m, 0, 0); }
static inline uint32_t get_mouse_ex(PxMouseEx* m) { return (uint32_t)syscall3(SYS_GET_MOUSE, (uint64_t)m, 3, 0); }
static inline int poll_mouse_event(PxMouseEv* ev) { return (int)syscall3(SYS_GET_MOUSE, (uint64_t)ev, 4, 0); }
static inline uint32_t wait_click(PxMouse* m) { return (uint32_t)syscall3(SYS_GET_MOUSE, (uint64_t)m, 1, 0); }
static inline uint32_t wait_mouse(PxMouse* m) { return (uint32_t)syscall3(SYS_GET_MOUSE, (uint64_t)m, 2, 0); }

#ifndef PX_NO_LIBC_CONFLICTS
static inline void printf(const char* s) {
    uint64_t n = 0;
    while (s[n]) n++;
    sys_write(s, n);
}
#endif

static inline void sys_yield(void) { syscall3(SYS_YIELD, 0, 0, 0); }
typedef px_screen_info_t PxScreenInfo;
static inline void sys_sleep_ms(uint64_t ms) { syscall3(SYS_SLEEP_MS, ms, 0, 0); }
static inline int sys_screen_info(PxScreenInfo* out) { return (int)syscall3(SYS_SCREEN_INFO, (uint64_t)out, 0, 0); }
static inline int sys_spawn_async(const char* p, const char* args) { return (int)syscall3(SYS_SPAWN_ASYNC, (uint64_t)p, (uint64_t)args, 0); }
static inline int sys_spawn_async_as(const char* p, const char* args, uint32_t uid, uint32_t gid) { return (int)syscall3(SYS_SPAWN_ASYNC_AS, (uint64_t)p, (uint64_t)args, ((uint64_t)uid << 32) | (uint64_t)gid); }
static inline uint64_t sys_get_ticks(void) { return (uint64_t)syscall3(SYS_GET_TICKS, 0, 0, 0); }
static inline int get_scancode(int blocking) { return (int)syscall3(SYS_GET_SCANCODE, (uint64_t)blocking, 0, 0); }
static inline int fs_read(const char* p, void* b, uint64_t max) { return (int)syscall3(SYS_FS_READ, (uint64_t)p, (uint64_t)b, max); }
static inline int fs_write(const char* p, const void* b, uint64_t sz) { return (int)syscall3(SYS_FS_WRITE, (uint64_t)p, (uint64_t)b, sz); }
static inline int fs_mkdir(const char* p) { return (int)syscall3(SYS_FS_MKDIR, (uint64_t)p, 0, 0); }
static inline int fs_is_dir(const char* p) { return (int)syscall3(SYS_FS_IS_DIR, (uint64_t)p, 0, 0); }
static inline int fs_list(const char* p, PxDirEntry* out, uint64_t max) { return (int)syscall3(SYS_FS_LIST, (uint64_t)p, (uint64_t)out, max); }
static inline void fs_mkfs(void) { syscall3(SYS_FS_MKFS, 0, 0, 0); }
static inline int sys_spawn(const char* p) { return (int)syscall3(SYS_SPAWN, (uint64_t)p, 0, 0); }
static inline int sys_spawn_args(const char* p, const char* args) { return (int)syscall3(SYS_SPAWN, (uint64_t)p, (uint64_t)args, 0); }
static inline uint64_t sys_wait(int tid) { return (uint64_t)syscall3(SYS_WAIT, (uint64_t)tid, 0, 0); }
static inline int sys_ps(PxTaskInfo* out, uint64_t max) { return (int)syscall3(SYS_PS, (uint64_t)out, max, 0); }
static inline int sys_cores(PxCpuInfo* out, uint64_t max) { return (int)syscall3(SYS_CORES, (uint64_t)out, max, 0); }
static inline void sys_reboot(void) { syscall3(SYS_REBOOT, 0, 0, 0); }
static inline void sys_shutdown(void) { syscall3(SYS_SHUTDOWN, 0, 0, 0); }
static inline void sys_out_begin(int x, int y) { syscall3(SYS_CLEAR, 1, (uint64_t)x, (uint64_t)y); }
static inline int sys_out_capture(uint64_t op, void* buf, uint64_t len) { return (int)syscall3(SYS_OUT_CAPTURE, op, (uint64_t)buf, len); }
static inline int sys_out_read(char* buf, uint64_t max) { return (int)syscall3(SYS_OUT_CAPTURE, 2, (uint64_t)buf, max); }
static inline int fs_remove(const char* p) { return (int)syscall3(SYS_FS_REMOVE, (uint64_t)p, 0, 0); }
static inline uint32_t* sys_map_fb(void) { return (uint32_t*)syscall3(SYS_MAP_FB, 0, 0, 0); }
static inline void sys_fb_flush(void) { syscall3(SYS_FB_FLUSH, 0, 0, 0); }
static inline void sys_fb_flush_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h) { syscall3(SYS_FB_FLUSH_RECT, ((uint64_t)x << 32) | y, ((uint64_t)w << 32) | h, 0); }
#define SHM_FLAG_PUBLIC 1ULL
static inline int sys_shm_alloc(uint64_t size) { return (int)syscall3(SYS_SHM_ALLOC, size, 0, 0); }
static inline int sys_shm_alloc_flags(uint64_t size, uint64_t flags) { return (int)syscall3(SYS_SHM_ALLOC, size, flags, 0); }
static inline void* sys_shm_map(int id) { return (void*)syscall3(SYS_SHM_MAP, (uint64_t)id, 0, 0); }

#ifndef PX_USER_GFX
static inline void drawRect(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                            uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    PxGfxArgs args = { x, y, w, h, r, g, b, a };
    syscall3(SYS_DRAW_RECT, (uint64_t)&args, 0, 0);
}
static inline void drawPoint(uint32_t x, uint32_t y, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    drawRect(x, y, 1, 1, r, g, b, a);
}
static inline void drawLine(uint32_t x1, uint32_t y1, uint32_t x2, uint32_t y2,
                            uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    PxGfxArgs args = { x1, y1, x2, y2, r, g, b, a };
    syscall3(SYS_DRAW_LINE, (uint64_t)&args, 0, 0);
}
static inline void fillScreen(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    drawRect(0, 0, 1920, 1080, r, g, b, a);
}
static inline void drawText(const char* text, uint32_t x, uint32_t y,
                            uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    PxTextArgs args = { (uint64_t)text, x, y, r, g, b, a, 0 };
    syscall3(SYS_DRAW_TEXT, (uint64_t)&args, 0, 0);
}
static inline void drawEllipse(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                               uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    PxGfxArgs args = { x, y, w, h, r, g, b, a };
    syscall3(SYS_DRAW_ELLIPSE, (uint64_t)&args, 0, 0);
}
static inline uint32_t measureText(const char* text) {
    return (uint32_t)syscall3(SYS_MEASURE_TEXT, (uint64_t)text, 0, 0);
}
static inline void swapBuffers(void) { syscall3(SYS_SWAP, 0, 0, 0); }
static inline void drawRoundedRect(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                                   uint32_t xRadius, uint32_t yRadius, uint32_t mode,
                                   uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    PxRoundRectArgs args = { x, y, w, h, xRadius, yRadius, mode, r, g, b, a };
    syscall3(SYS_DRAW_ROUND_RECT, (uint64_t)&args, 0, 0);
}
static inline void drawArc(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                           int32_t startAngle, int32_t spanAngle,
                           uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    PxArcArgs args = { x, y, w, h, startAngle, spanAngle, r, g, b, a };
    syscall3(SYS_DRAW_ARC, (uint64_t)&args, 0, 0);
}
static inline void drawPie(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                           int32_t startAngle, int32_t spanAngle,
                           uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    PxArcArgs args = { x, y, w, h, startAngle, spanAngle, r, g, b, a };
    syscall3(SYS_DRAW_PIE, (uint64_t)&args, 0, 0);
}
static inline void drawChord(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                             int32_t startAngle, int32_t spanAngle,
                             uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    PxArcArgs args = { x, y, w, h, startAngle, spanAngle, r, g, b, a };
    syscall3(SYS_DRAW_CHORD, (uint64_t)&args, 0, 0);
}
static inline void fillEllipse(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                               uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    PxGfxArgs args = { x, y, w, h, r, g, b, a };
    syscall3(SYS_FILL_ELLIPSE, (uint64_t)&args, 0, 0);
}
static inline void fillRoundedRect(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                                   uint32_t xRadius, uint32_t yRadius, uint32_t mode,
                                   uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    PxRoundRectArgs args = { x, y, w, h, xRadius, yRadius, mode, r, g, b, a };
    syscall3(SYS_FILL_ROUND_RECT, (uint64_t)&args, 0, 0);
}
#endif

/* Примитивы пользовательских драйверов, гибридного VirtIO и сервисного IPC (43..61) */

typedef struct {
    uint32_t dev_id;
    uint16_t vendor_id;
    uint16_t device_id;
    uint32_t device_type;
    uint8_t  bus;
    uint8_t  slot;
    uint8_t  func;
    uint8_t  num_queues;
    uint32_t features_low;
    uint32_t features_high;
} __attribute__((packed)) PxVirtioDevInfo;

typedef struct {
    uint64_t desc_va;
    uint64_t avail_va;
    uint64_t used_va;
    uint16_t queue_size;
    uint16_t reserved[3];
} __attribute__((packed)) PxVirtioQueueInfo;

typedef struct {
    uint32_t offset;
    uint32_t len;
    uint64_t buf_va;
} __attribute__((packed)) PxVirtioCfgReq;

typedef px_svc_msg_t PxSvcMsg;

typedef px_svc_req_t PxSvcReq;

typedef px_svc_reply_t PxSvcReply;

static inline uint8_t  sys_inb(uint16_t port) { return (uint8_t)syscall3(SYS_IO_IN, port, 1, 0); }
static inline uint16_t sys_inw(uint16_t port) { return (uint16_t)syscall3(SYS_IO_IN, port, 2, 0); }
static inline uint32_t sys_inl(uint16_t port) { return (uint32_t)syscall3(SYS_IO_IN, port, 4, 0); }
static inline void sys_outb(uint16_t port, uint8_t v)  { syscall3(SYS_IO_OUT, port, 1, v); }
static inline void sys_outw(uint16_t port, uint16_t v) { syscall3(SYS_IO_OUT, port, 2, v); }
static inline void sys_outl(uint16_t port, uint32_t v) { syscall3(SYS_IO_OUT, port, 4, v); }
static inline int sys_insw(uint16_t port, void* buf, uint64_t words) { return (int)syscall3(SYS_IO_REP_INSW, port, (uint64_t)buf, words); }
static inline int sys_outsw(uint16_t port, const void* buf, uint64_t words) { return (int)syscall3(SYS_IO_REP_OUTSW, port, (uint64_t)buf, words); }

static inline void* sys_map_mmio(uint64_t phys, uint64_t size) { return (void*)syscall3(SYS_MAP_MMIO, phys, size, 0); }
static inline void* sys_dma_alloc(uint64_t size) { return (void*)syscall3(SYS_DMA_ALLOC, size, 0, 0); }
static inline uint64_t sys_virt_to_phys(const void* va) { return (uint64_t)syscall3(SYS_VIRT_TO_PHYS, (uint64_t)va, 0, 0); }
static inline int sys_blk_fallback(int write, uint64_t lba, void* buf) { return (int)syscall3(SYS_BLK_FALLBACK, (uint64_t)write, lba, (uint64_t)buf); }

static inline int sys_vio_enum(uint32_t idx, PxVirtioDevInfo* out) { return (int)syscall3(SYS_VIO_ENUM, idx, (uint64_t)out, 0); }
static inline int sys_vio_open(uint32_t dev_id, uint32_t feat_lo, uint32_t feat_hi) { return (int)syscall3(SYS_VIO_OPEN, dev_id, feat_lo, feat_hi); }
static inline int sys_vio_setup_queue(uint32_t dev_id, uint16_t qidx, PxVirtioQueueInfo* out) { return (int)syscall3(SYS_VIO_SETUP_QUEUE, dev_id, qidx, (uint64_t)out); }
static inline int sys_vio_ready(uint32_t dev_id, uint32_t ok) { return (int)syscall3(SYS_VIO_READY, dev_id, ok, 0); }
static inline int sys_vio_kick(uint32_t dev_id, uint16_t qidx, uint32_t flags) { return (int)syscall3(SYS_VIO_KICK, dev_id, qidx, flags); }
static inline int sys_vio_dev_cfg(uint32_t dev_id, uint32_t off, uint32_t len, void* buf) {
    PxVirtioCfgReq req = { off, len, (uint64_t)buf };
    return (int)syscall3(SYS_VIO_DEV_CFG, dev_id, (uint64_t)&req, 0);
}

static inline int sys_svc_register(const char* name, int shm_id) { return (int)syscall3(SYS_SVC_REGISTER, (uint64_t)name, (uint64_t)shm_id, 0); }
static inline int64_t sys_svc_call(const char* name, PxSvcMsg* msg, uint64_t timeout_ms) { return syscall3(SYS_SVC_CALL, (uint64_t)name, (uint64_t)msg, timeout_ms); }
static inline int sys_svc_recv(int svc_id, PxSvcReq* out_req) { return (int)syscall3(SYS_SVC_RECV, (uint64_t)svc_id, (uint64_t)out_req, 0); }
static inline int sys_svc_reply(int svc_id, uint32_t req_id, int64_t ret_val, uint32_t out_len) {
    PxSvcReply rep = { ret_val, out_len, 0 };
    return (int)syscall3(SYS_SVC_REPLY, (uint64_t)svc_id, req_id, (uint64_t)&rep);
}
static inline int sys_svc_exists(const char* name) { return (int)syscall3(SYS_SVC_EXISTS, (uint64_t)name, 0, 0); }
