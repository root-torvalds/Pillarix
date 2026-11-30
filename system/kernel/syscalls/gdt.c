#include <stdint.h>
#include "../kernel/kernel.h"

#define GDT_ENTRIES 7   /* 0:пустой, 1:код ядра, 2:данные ядра, 3:данные польз., 4:код польз., 5..6:TSS */
#define KSTACK_SIZE (16 * 1024)

#define MSR_EFER           0xC0000080U
#define MSR_STAR           0xC0000081U
#define MSR_LSTAR          0xC0000082U
#define MSR_FMASK          0xC0000084U
#define MSR_FS_BASE        0xC0000100U
#define MSR_KERNEL_GS_BASE 0xC0000102U

extern void linux_syscall_entry_asm(void);

struct __attribute__((packed)) Tss {
    uint32_t reserved0;
    uint64_t rsp0;
    uint64_t rsp1, rsp2;
    uint64_t reserved1;
    uint64_t ist[7];
    uint64_t reserved2;
    uint16_t reserved3;
    uint16_t iomap_base;
};

struct __attribute__((packed)) GdtPtr {
    uint16_t limit;
    uint64_t base;
};

typedef struct __attribute__((packed)) {
    uint64_t kstack;    /* [gs:0] */
    uint64_t user_rsp;  /* [gs:8] */
} CpuSyscallData;

static uint64_t cpu_gdt[MAX_CPUS][GDT_ENTRIES] __attribute__((aligned(16)));
static struct Tss cpu_tss[MAX_CPUS] __attribute__((aligned(16)));
static uint8_t cpu_kstack[MAX_CPUS][KSTACK_SIZE] __attribute__((aligned(16)));
static CpuSyscallData cpu_syscall_data[MAX_CPUS] __attribute__((aligned(16)));

static inline uint64_t rdmsr(uint32_t msr) {
    uint32_t lo, hi;
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((uint64_t)hi << 32) | lo;
}

static inline void wrmsr(uint32_t msr, uint64_t val) {
    uint32_t lo = (uint32_t)(val & 0xFFFFFFFFULL);
    uint32_t hi = (uint32_t)(val >> 32);
    __asm__ volatile("wrmsr" : : "c"(msr), "a"(lo), "d"(hi));
}

static void init_syscall_msr_cpu(int cpu_id) {
    uint64_t efer = rdmsr(MSR_EFER);
    efer |= 1ULL; /* Бит EFER.SCE */
    wrmsr(MSR_EFER, efer);

    /* STAR[47:32] = KERNEL_CS (0x08), STAR[63:48] = 0x10 -> sysretq CS=0x23, SS=0x1B */
    uint64_t star = ((uint64_t)0x0010ULL << 48) | ((uint64_t)KERNEL_CS << 32);
    wrmsr(MSR_STAR, star);
    wrmsr(MSR_LSTAR, (uint64_t)linux_syscall_entry_asm);
    wrmsr(MSR_FMASK, 0x200ULL); /* Сбрасываем IF при входе в syscall */

    cpu_syscall_data[cpu_id].kstack = (uint64_t)(cpu_kstack[cpu_id] + KSTACK_SIZE);
    cpu_syscall_data[cpu_id].user_rsp = 0;
    wrmsr(MSR_KERNEL_GS_BASE, (uint64_t)&cpu_syscall_data[cpu_id]);
}

void init_gdt_cpu(int cpu_id) {
    if (cpu_id < 0 || cpu_id >= MAX_CPUS) return;

    __asm__ volatile("cli");

    uint64_t* gdt = cpu_gdt[cpu_id];
    struct Tss* tss = &cpu_tss[cpu_id];

    gdt[0] = 0ULL;
    gdt[1] = 0x00AF9A000000FFFFULL;   /* 0x08: 64-битный код ядра */
    gdt[2] = 0x00CF92000000FFFFULL;   /* 0x10: данные ядра */
    gdt[3] = 0x00CFF2000000FFFFULL;   /* 0x18: данные пользователя (DPL=3) */
    gdt[4] = 0x00AFFA000000FFFFULL;   /* 0x20: 64-битный код пользователя (DPL=3) */

    uint64_t base  = (uint64_t)tss;
    uint64_t limit = sizeof(struct Tss) - 1;
    gdt[5] = (limit & 0xFFFF)
           | ((base & 0xFFFFFF) << 16)
           | (0x89ULL << 40)
           | (((limit >> 16) & 0xF) << 48)
           | (((base >> 24) & 0xFF) << 56);
    gdt[6] = base >> 32;

    for (uint32_t i = 0; i < sizeof(struct Tss); i++) ((uint8_t*)tss)[i] = 0;
    tss->rsp0       = (uint64_t)(cpu_kstack[cpu_id] + KSTACK_SIZE);
    tss->iomap_base = sizeof(struct Tss);

    struct GdtPtr p = { sizeof(cpu_gdt[cpu_id]) - 1, (uint64_t)gdt };
    __asm__ volatile(
        "lgdt %0\n\t"
        "mov $0x10, %%ax\n\t"
        "mov %%ax, %%ds\n\t"
        "mov %%ax, %%es\n\t"
        "mov %%ax, %%ss\n\t"
        "xor %%ax, %%ax\n\t"
        "mov %%ax, %%fs\n\t"
        "mov %%ax, %%gs\n\t"
        "pushq $0x08\n\t"
        "leaq 1f(%%rip), %%rax\n\t"
        "pushq %%rax\n\t"
        "lretq\n\t"
        "1:\n\t"
        : : "m"(p) : "rax", "memory"
    );
    __asm__ volatile("ltr %0" : : "r"((uint16_t)TSS_SEL));

    init_syscall_msr_cpu(cpu_id);
}

void init_gdt(void) {
    init_gdt_cpu(0);
}

void gdt_set_tss_rsp0(int cpu_id, uint64_t rsp0) {
    if (cpu_id >= 0 && cpu_id < MAX_CPUS) {
        cpu_tss[cpu_id].rsp0 = rsp0;
        cpu_syscall_data[cpu_id].kstack = rsp0;
    }
}

uint64_t gdt_get_cpu_stack_top(int cpu_id) {
    if (cpu_id < 0 || cpu_id >= MAX_CPUS) return 0;
    return (uint64_t)(cpu_kstack[cpu_id] + KSTACK_SIZE);
}

void gdt_set_fs_base(uint64_t base) {
    wrmsr(MSR_FS_BASE, base);
}

uint64_t gdt_get_fs_base(void) {
    return rdmsr(MSR_FS_BASE);
}
