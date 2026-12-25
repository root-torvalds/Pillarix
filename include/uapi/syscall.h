#pragma once

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Единая таблица номеров системных вызовов Pillarix OS (0..68).
 * Используется одновременно в C-ядре, Rust-подсистеме и C++/Qt user-space. */

#define SYS_EXIT            0u
#define SYS_WRITE           1u
#define SYS_GETKEY          2u
#define SYS_CLEAR           3u
#define SYS_DRAW_RECT       4u
#define SYS_DRAW_LINE       5u
#define SYS_SWAP            6u
#define SYS_GET_MOUSE       7u
#define SYS_DRAW_TEXT       8u
#define SYS_DRAW_ELLIPSE    9u
#define SYS_MEASURE_TEXT    10u
#define SYS_DRAW_ROUND_RECT 11u
#define SYS_DRAW_ARC        12u
#define SYS_DRAW_PIE        13u
#define SYS_DRAW_CHORD      14u
#define SYS_FILL_ELLIPSE    15u
#define SYS_FILL_ROUND_RECT 16u
#define SYS_YIELD           17u
#define SYS_GET_TICKS       18u
#define SYS_GET_SCANCODE    19u
#define SYS_FS_READ         20u
#define SYS_FS_WRITE        21u
#define SYS_FS_MKDIR        22u
#define SYS_FS_IS_DIR       23u
#define SYS_FS_LIST         24u
#define SYS_FS_MKFS         25u
#define SYS_SPAWN           26u
#define SYS_WAIT            27u
#define SYS_PS              28u
#define SYS_CORES           29u
#define SYS_REBOOT          30u
#define SYS_SHUTDOWN        31u
#define SYS_FS_REMOVE       32u
#define SYS_MAP_FB          33u
#define SYS_FB_FLUSH        34u
#define SYS_SHM_ALLOC       35u
#define SYS_SHM_MAP         36u
#define SYS_OUT_BEGIN       37u
#define SYS_OUT_CAPTURE     38u
#define SYS_FB_FLUSH_RECT   39u
#define SYS_SLEEP_MS        40u
#define SYS_SCREEN_INFO     41u
#define SYS_SPAWN_ASYNC     42u
#define SYS_IO_IN           43u
#define SYS_IO_OUT          44u
#define SYS_IO_REP_INSW     45u
#define SYS_IO_REP_OUTSW    46u
#define SYS_MAP_MMIO        47u
#define SYS_DMA_ALLOC       48u
#define SYS_VIRT_TO_PHYS    49u
#define SYS_BLK_FALLBACK    50u
#define SYS_VIO_ENUM        51u
#define SYS_VIO_OPEN        52u
#define SYS_VIO_SETUP_QUEUE 53u
#define SYS_VIO_READY       54u
#define SYS_VIO_KICK        55u
#define SYS_VIO_DEV_CFG     56u
#define SYS_SVC_REGISTER    57u
#define SYS_SVC_CALL        58u
#define SYS_SVC_RECV        59u
#define SYS_SVC_REPLY       60u
#define SYS_SVC_EXISTS      61u
#define SYS_SPAWN_ASYNC_AS  62u
#define SYS_VIRGL_STATUS    63u
#define SYS_VIRGL_UPLOAD    64u
#define SYS_VIRGL_BLIT      65u
#define SYS_VIRGL_FLUSH     66u
#define SYS_WAIT_INPUT      67u
#define SYS_SET_PRIORITY    68u

#define PX_SYSCALL_COUNT    69u

/* Linux-совместимые POSIX syscall номера (через musl ::syscall) */
#ifndef SYS_memfd_create
#define SYS_memfd_create    319u
#endif
#define SYSCALL_VECTOR      0x80u
#define PLX_MAGIC           0x30584C50u

typedef struct {
    uint32_t magic;
    uint32_t entry;
    uint32_t mem_size;
    uint32_t flags;
} px_plx_header_t;

PX_STATIC_ASSERT(sizeof(px_plx_header_t) == 16, "px_plx_header_t must be 16 bytes");

#if !defined(PX_UAPI_NO_INLINE_SYSCALL) && defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
static inline int64_t px_syscall3(uint64_t n, uint64_t a1, uint64_t a2, uint64_t a3) {
    int64_t ret;
    uint64_t d1, d2, d3;
    __asm__ volatile("int $0x80"
        : "=a"(ret), "=D"(d1), "=S"(d2), "=d"(d3)
        : "a"(n), "1"(a1), "2"(a2), "3"(a3)
        : "rcx", "r8", "r9", "r10", "r11", "memory");
    return ret;
}
#endif

#ifdef __cplusplus
}
#endif
