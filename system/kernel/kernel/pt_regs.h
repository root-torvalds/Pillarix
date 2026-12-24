#pragma once
#include <stddef.h>
#include <stdint.h>

/*
 * Типизированный снимок регистров на стеке ядра при входе через linux_syscall_entry_asm.
 * Верх стека kstack_top соответствует (const uint8_t*)regs + sizeof(struct pt_regs).
 */
typedef struct pt_regs {
    uint64_t _pad_align; /* top - 144 */
    uint64_t r10;        /* top - 136 */
    uint64_t r9;         /* top - 128 */
    uint64_t r8;         /* top - 120 */
    uint64_t rdx;        /* top - 112 */
    uint64_t rsi;        /* top - 104 */
    uint64_t rdi;        /* top - 96  */
    uint64_t r15;        /* top - 88  */
    uint64_t r14;        /* top - 80  */
    uint64_t r13;        /* top - 72  */
    uint64_t r12;        /* top - 64  */
    uint64_t rbp;        /* top - 56  */
    uint64_t rbx;        /* top - 48  */
    uint64_t rip;        /* top - 40  */
    uint64_t cs;         /* top - 32  */
    uint64_t rflags;     /* top - 24  */
    uint64_t rsp;        /* top - 16  */
    uint64_t ss;         /* top - 8   */
} pt_regs_t;

/*
 * Кадр переключения контекста, совпадающий с порядком push/pop
 * в timer_handler_asm и sched_yield_asm (interrupts.asm).
 */
typedef struct switch_frame {
    uint64_t r15;
    uint64_t r14;
    uint64_t r13;
    uint64_t r12;
    uint64_t r11;
    uint64_t r10;
    uint64_t r9;
    uint64_t r8;
    uint64_t rbp;
    uint64_t rdi;
    uint64_t rsi;
    uint64_t rdx;
    uint64_t rcx;
    uint64_t rbx;
    uint64_t rax;
    uint64_t rip;
    uint64_t cs;
    uint64_t rflags;
    uint64_t rsp;
    uint64_t ss;
} switch_frame_t;

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(pt_regs_t) == 144, "pt_regs_t must match linux_syscall_entry_asm frame (144 bytes)");
_Static_assert(offsetof(pt_regs_t, r10)    == 8,   "pt_regs_t.r10 offset");
_Static_assert(offsetof(pt_regs_t, r9)     == 16,  "pt_regs_t.r9 offset");
_Static_assert(offsetof(pt_regs_t, r8)     == 24,  "pt_regs_t.r8 offset");
_Static_assert(offsetof(pt_regs_t, rdx)    == 32,  "pt_regs_t.rdx offset");
_Static_assert(offsetof(pt_regs_t, rsi)    == 40,  "pt_regs_t.rsi offset");
_Static_assert(offsetof(pt_regs_t, rdi)    == 48,  "pt_regs_t.rdi offset");
_Static_assert(offsetof(pt_regs_t, r15)    == 56,  "pt_regs_t.r15 offset");
_Static_assert(offsetof(pt_regs_t, r14)    == 64,  "pt_regs_t.r14 offset");
_Static_assert(offsetof(pt_regs_t, r13)    == 72,  "pt_regs_t.r13 offset");
_Static_assert(offsetof(pt_regs_t, r12)    == 80,  "pt_regs_t.r12 offset");
_Static_assert(offsetof(pt_regs_t, rbp)    == 88,  "pt_regs_t.rbp offset");
_Static_assert(offsetof(pt_regs_t, rbx)    == 96,  "pt_regs_t.rbx offset");
_Static_assert(offsetof(pt_regs_t, rip)    == 104, "pt_regs_t.rip offset");
_Static_assert(offsetof(pt_regs_t, cs)     == 112, "pt_regs_t.cs offset");
_Static_assert(offsetof(pt_regs_t, rflags) == 120, "pt_regs_t.rflags offset");
_Static_assert(offsetof(pt_regs_t, rsp)    == 128, "pt_regs_t.rsp offset");
_Static_assert(offsetof(pt_regs_t, ss)     == 136, "pt_regs_t.ss offset");
_Static_assert(sizeof(switch_frame_t) == 160, "switch_frame_t must match timer_handler_asm frame (160 bytes)");
#elif defined(__cplusplus)
static_assert(sizeof(pt_regs_t) == 144, "pt_regs_t must match linux_syscall_entry_asm frame (144 bytes)");
static_assert(sizeof(switch_frame_t) == 160, "switch_frame_t must match timer_handler_asm frame (160 bytes)");
#endif

static inline const pt_regs_t* pt_regs_from_kstack_top(uint64_t kstack_top) {
    return (const pt_regs_t*)(kstack_top - sizeof(pt_regs_t));
}
