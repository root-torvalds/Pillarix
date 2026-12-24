#include <stdint.h>
#include "../kernel/kernel.h"
extern void shrink_alloc(void* ptr, unsigned long new_size);
extern int sched_current_tid(void);
extern void posix_inherit_creds(int parent_tid, int child_tid);
extern void posix_set_task_creds(int tid, uint32_t uid, uint32_t gid, int parent_tid);

/* Динамический загрузчик (PLX0 + ELF64): ET_EXEC, ET_DYN (static-pie), PT_TLS, auxv */

#define PX_MAX_LOAD_PROBE (32 * 1024 * 1024) /* Макс. размер бинарника 32 МБ */
#define USER_HEAP_RESERVE (64 * 1024 * 1024) /* 64 МБ под brk/mmap */
#define USER_STACK        (512 * 1024)       /* Стек пользователя 512 КБ (нужен для C++ / Qt 6) */
#define USER_SLOTS        MAX_TASKS
#define MAX_CMD_ARGS      16

#define ELF_MAGIC 0x464C457Fu /* Магик "\x7FELF" */
#define ET_EXEC   2
#define ET_DYN    3
#define EM_X86_64 62
#define PT_LOAD   1
#define PT_INTERP 3
#define PT_PHDR   6
#define PT_TLS    7

/* Теги auxiliary vector (ABI Linux x86-64 / musl) */
#define AT_NULL   0
#define AT_PHDR   3
#define AT_PHENT  4
#define AT_PHNUM  5
#define AT_PAGESZ 6
#define AT_BASE   7
#define AT_FLAGS  8
#define AT_ENTRY  9
#define AT_UID    11
#define AT_EUID   12
#define AT_GID    13
#define AT_EGID   14
#define AT_CLKTCK 17
#define AT_SECURE 23
#define AT_RANDOM 25
#define AT_EXECFN 31

typedef struct __attribute__((packed)) {
    uint32_t e_magic;
    uint8_t  e_class;
    uint8_t  e_data;
    uint8_t  e_version;
    uint8_t  e_osabi;
    uint8_t  e_abiversion;
    uint8_t  e_pad[7];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_ev;
    uint64_t e_entry;
    uint64_t e_phoff;
    uint64_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
} Elf64_Ehdr;

typedef struct __attribute__((packed)) {
    uint32_t p_type;
    uint32_t p_flags;
    uint64_t p_offset;
    uint64_t p_vaddr;
    uint64_t p_paddr;
    uint64_t p_filesz;
    uint64_t p_memsz;
    uint64_t p_align;
} Elf64_Phdr;

typedef struct {
    uint64_t tls_vaddr;
    uint64_t tls_phys;
    uint64_t tls_filesz;
    uint64_t tls_memsz;
    uint64_t tls_align;
    int      has_tls;
} Elf64_TlsInfo;

static void*    slot_raw_ptr[USER_SLOTS];
static uint8_t* slot_mem_base[USER_SLOTS];
static uint64_t slot_mem_size[USER_SLOTS];
static uint8_t  user_slot_used[USER_SLOTS];
static uint64_t slot_elf_va_base[USER_SLOTS];
static uint64_t slot_elf_va_size[USER_SLOTS];
static uint64_t slot_cr3[USER_SLOTS];
static void*    slot_interp_raw[USER_SLOTS];
static spinlock_t vm_lock = SPINLOCK_INIT;

static void* alloc_aligned_4k(uint64_t size, void** out_raw) {
    uint8_t* raw = (uint8_t*)malloc((unsigned long)(size + 4096));
    if (!raw) {
        *out_raw = 0;
        return 0;
    }
    *out_raw = raw;
    uint64_t aligned = ((uint64_t)raw + 4095ULL) & ~4095ULL;
    return (void*)aligned;
}

#define PTE_P         1ULL
#define PTE_RW        2ULL
#define PTE_US        4ULL
#define PTE_PS        0x80ULL
#define PTE_PROT_NONE (1ULL << 9) /* AVL-бит: пользовательская страница с PROT_NONE */
#define PTE_NX        (1ULL << 63)
#define PTE_ADDR      0x000FFFFFFFFFF000ULL
#define USER_VA_LIMIT 0x0000800000000000ULL
#define CR4_SMAP_BIT  (1ULL << 21)
#define PX_EFAULT     (-14)

static inline int uaccess_smap_enabled(void) {
    uint64_t cr4 = 0;
    __asm__ volatile("mov %%cr4, %0" : "=r"(cr4));
    return (cr4 & CR4_SMAP_BIT) != 0;
}

static inline void uaccess_stac(int smap) {
    if (smap) __asm__ volatile("stac" ::: "memory");
}

static inline void uaccess_clac(int smap) {
    if (smap) __asm__ volatile("clac" ::: "memory");
}

static int user_range_ok_locked(uint64_t cr3, uint64_t ptr, uint64_t len, int write) {
    if (len == 0) return 1;
    if (ptr == 0 || ptr >= USER_VA_LIMIT || len > USER_VA_LIMIT - ptr) return 0;
    if (cr3 == 0) return 0;

    uint64_t va = ptr & ~0xFFFULL;
    uint64_t end = ptr + len;
    for (; va < end; va += 4096) {
        uint64_t* t = (uint64_t*)(cr3 & PTE_ADDR);
        int ok = 0;
        for (int lvl = 3; lvl >= 0; lvl--) {
            uint64_t idx = (va >> (12 + 9 * lvl)) & 0x1FF;
            uint64_t e = t[idx];
            if (!(e & PTE_P)) break;
            if (!(e & PTE_US)) break;
            if (write && !(e & PTE_RW)) break;
            if (lvl == 0 || (lvl <= 2 && (e & PTE_PS))) {
                if (e & PTE_PROT_NONE) break;
                ok = 1;
                break;
            }
            t = (uint64_t*)(e & PTE_ADDR);
        }
        if (!ok) return 0;
    }
    return 1;
}

int user_ptr_ok(uint64_t ptr, uint64_t len) {
    if (len == 0) return 1;
    if (ptr == 0 || ptr >= USER_VA_LIMIT || len > USER_VA_LIMIT - ptr) return 0;
    uint64_t irq_flags = spin_lock_irqsave(&vm_lock);
    uint64_t cur_cr3 = 0;
    __asm__ volatile("mov %%cr3, %0" : "=r"(cur_cr3));
    int ok = user_range_ok_locked(cur_cr3, ptr, len, 0);
    spin_unlock_irqrestore(&vm_lock, irq_flags);
    return ok;
}

int user_ptr_ok_write(uint64_t ptr, uint64_t len) {
    if (len == 0) return 1;
    if (ptr == 0 || ptr >= USER_VA_LIMIT || len > USER_VA_LIMIT - ptr) return 0;
    uint64_t irq_flags = spin_lock_irqsave(&vm_lock);
    uint64_t cur_cr3 = 0;
    __asm__ volatile("mov %%cr3, %0" : "=r"(cur_cr3));
    int ok = user_range_ok_locked(cur_cr3, ptr, len, 1);
    spin_unlock_irqrestore(&vm_lock, irq_flags);
    return ok;
}

int copy_from_user_cr3_safe(uint64_t expected_cr3, void* kdst, uint64_t uptr, uint64_t len) {
    if (len == 0) return 0;
    if (!kdst || uptr == 0 || uptr >= USER_VA_LIMIT || len > USER_VA_LIMIT - uptr) {
        return PX_EFAULT;
    }
    uint8_t* dst = (uint8_t*)kdst;
    int smap = uaccess_smap_enabled();
    uint64_t done = 0;

    while (done < len) {
        uint64_t va = uptr + done;
        uint64_t page_rem = 4096ULL - (va & 0xFFFULL);
        uint64_t chunk = len - done;
        if (chunk > page_rem) chunk = page_rem;

        uint64_t irq_flags = spin_lock_irqsave(&vm_lock);
        uint64_t cur_cr3 = 0;
        __asm__ volatile("mov %%cr3, %0" : "=r"(cur_cr3));
        if (expected_cr3 != 0 && (cur_cr3 & PTE_ADDR) != (expected_cr3 & PTE_ADDR)) {
            spin_unlock_irqrestore(&vm_lock, irq_flags);
            return PX_EFAULT;
        }
        if (!user_range_ok_locked(cur_cr3, va, chunk, 0)) {
            spin_unlock_irqrestore(&vm_lock, irq_flags);
            return PX_EFAULT;
        }
        uaccess_stac(smap);
        const uint8_t* src = (const uint8_t*)va;
        for (uint64_t i = 0; i < chunk; i++) {
            dst[done + i] = src[i];
        }
        uaccess_clac(smap);
        spin_unlock_irqrestore(&vm_lock, irq_flags);
        done += chunk;
    }
    return 0;
}

int copy_from_user_safe(void* kdst, uint64_t uptr, uint64_t len) {
    return copy_from_user_cr3_safe(0, kdst, uptr, len);
}

int copy_to_user_safe(uint64_t uptr, const void* ksrc, uint64_t len) {
    if (len == 0) return 0;
    if (!ksrc || uptr == 0 || uptr >= USER_VA_LIMIT || len > USER_VA_LIMIT - uptr) {
        return PX_EFAULT;
    }
    const uint8_t* src = (const uint8_t*)ksrc;
    int smap = uaccess_smap_enabled();
    uint64_t done = 0;

    while (done < len) {
        uint64_t va = uptr + done;
        uint64_t page_rem = 4096ULL - (va & 0xFFFULL);
        uint64_t chunk = len - done;
        if (chunk > page_rem) chunk = page_rem;

        uint64_t irq_flags = spin_lock_irqsave(&vm_lock);
        uint64_t cur_cr3 = 0;
        __asm__ volatile("mov %%cr3, %0" : "=r"(cur_cr3));
        if (!user_range_ok_locked(cur_cr3, va, chunk, 1)) {
            spin_unlock_irqrestore(&vm_lock, irq_flags);
            return PX_EFAULT;
        }
        uaccess_stac(smap);
        uint8_t* dst = (uint8_t*)va;
        for (uint64_t i = 0; i < chunk; i++) {
            dst[i] = src[done + i];
        }
        uaccess_clac(smap);
        spin_unlock_irqrestore(&vm_lock, irq_flags);
        done += chunk;
    }
    return 0;
}

#define PT_BOOTSTRAP_PAGES 512
#define PT_SLAB_PAGES      64

typedef struct PtFreeNode {
    struct PtFreeNode* next;
} PtFreeNode;

static uint64_t pt_bootstrap_pool[PT_BOOTSTRAP_PAGES][512] __attribute__((aligned(4096)));
static int pt_bootstrap_used = 0;
static PtFreeNode* pt_free_list = 0;

static void free_pt_page(uint64_t* pt) {
    if (!pt) return;
    PtFreeNode* node = (PtFreeNode*)pt;
    node->next = pt_free_list;
    pt_free_list = node;
}

static uint64_t* alloc_pt_page(void) {
    if (pt_free_list) {
        uint64_t* t = (uint64_t*)pt_free_list;
        pt_free_list = pt_free_list->next;
        for (int i = 0; i < 512; i++) t[i] = 0;
        return t;
    }
    if (pt_bootstrap_used < PT_BOOTSTRAP_PAGES) {
        uint64_t* t = pt_bootstrap_pool[pt_bootstrap_used++];
        for (int i = 0; i < 512; i++) t[i] = 0;
        return t;
    }
    /* Динамически расширяем переиспользуемый слэб таблиц страниц из кучи ядра */
    void* raw = 0;
    uint8_t* slab = (uint8_t*)alloc_aligned_4k((uint64_t)PT_SLAB_PAGES * 4096ULL, &raw);
    if (!slab) return 0;
    for (int p = 1; p < PT_SLAB_PAGES; p++) {
        free_pt_page((uint64_t*)(slab + (uint64_t)p * 4096ULL));
    }
    uint64_t* t = (uint64_t*)slab;
    for (int i = 0; i < 512; i++) t[i] = 0;
    return t;
}

static uint64_t* split_large(uint64_t e, int lvl) {
    uint64_t* t = alloc_pt_page();
    if (!t) return 0;

    uint64_t base  = e & (lvl == 2 ? 0x000FFFFFC0000000ULL : 0x000FFFFFFFE00000ULL);
    uint64_t step  = (lvl == 2) ? (1ULL << 21) : 4096;
    uint64_t flags = (e & 0xFFF) | (e & PTE_NX);
    if (lvl == 1) flags &= ~PTE_PS;

    for (uint64_t i = 0; i < 512; i++) t[i] = (base + i * step) | flags;
    return t;
}

static uint64_t g_kernel_cr3 = 0;

static uint64_t vm_create_user_cr3(void) {
    uint64_t irq_flags = spin_lock_irqsave(&vm_lock);
    uint64_t cr0, cur_cr3;
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    __asm__ volatile("mov %0, %%cr0" : : "r"(cr0 & ~(1ULL << 16)) : "memory");
    __asm__ volatile("mov %%cr3, %0" : "=r"(cur_cr3));
    if (g_kernel_cr3 == 0) g_kernel_cr3 = cur_cr3;

    uint64_t* k_pml4 = (uint64_t*)(g_kernel_cr3 & PTE_ADDR);
    uint64_t* u_pml4 = alloc_pt_page();
    if (!u_pml4) {
        __asm__ volatile("mov %0, %%cr0" : : "r"(cr0) : "memory");
        spin_unlock_irqrestore(&vm_lock, irq_flags);
        return 0;
    }
    for (int i = 0; i < 512; i++) u_pml4[i] = k_pml4[i];

    /* Приватная копия PDPT[0] и PD[0], чтобы ET_EXEC процессы не пересекались по 0x400000 */
    if (k_pml4[0] & PTE_P) {
        uint64_t* k_pdpt = (uint64_t*)(k_pml4[0] & PTE_ADDR);
        uint64_t* u_pdpt = alloc_pt_page();
        if (u_pdpt) {
            for (int i = 0; i < 512; i++) u_pdpt[i] = k_pdpt[i];
            if ((k_pdpt[0] & PTE_P) && !(k_pdpt[0] & PTE_PS)) {
                uint64_t* k_pd = (uint64_t*)(k_pdpt[0] & PTE_ADDR);
                uint64_t* u_pd = alloc_pt_page();
                if (u_pd) {
                    for (int i = 0; i < 512; i++) u_pd[i] = k_pd[i];
                    u_pdpt[0] = ((uint64_t)u_pd & PTE_ADDR) | (k_pdpt[0] & 0xFFFULL) | PTE_P | PTE_RW | PTE_US;
                }
            }
            u_pml4[0] = ((uint64_t)u_pdpt & PTE_ADDR) | (k_pml4[0] & 0xFFFULL) | PTE_P | PTE_RW | PTE_US;
        }
    }

    __asm__ volatile("mov %0, %%cr0" : : "r"(cr0) : "memory");
    spin_unlock_irqrestore(&vm_lock, irq_flags);
    return (uint64_t)u_pml4;
}

static void vm_destroy_level(uint64_t* u_tbl, uint64_t* k_tbl, int lvl) {
    if (!u_tbl || u_tbl == k_tbl) return;
    if (lvl > 0) {
        for (int i = 0; i < 512; i++) {
            uint64_t ue = u_tbl[i];
            if (!(ue & PTE_P)) continue;
            if (lvl <= 2 && (ue & PTE_PS)) continue;
            uint64_t* u_child = (uint64_t*)(ue & PTE_ADDR);
            uint64_t* k_child = 0;
            if (k_tbl && (k_tbl[i] & PTE_P) && !(lvl <= 2 && (k_tbl[i] & PTE_PS))) {
                k_child = (uint64_t*)(k_tbl[i] & PTE_ADDR);
            }
            if (u_child != k_child) {
                vm_destroy_level(u_child, k_child, lvl - 1);
            }
        }
    }
    free_pt_page(u_tbl);
}

static void vm_destroy_user_cr3(uint64_t cr3) {
    if (!cr3 || cr3 == g_kernel_cr3) return;
    uint64_t irq_flags = spin_lock_irqsave(&vm_lock);
    uint64_t cur_cr3 = 0;
    __asm__ volatile("mov %%cr3, %0" : "=r"(cur_cr3));
    if (cur_cr3 == cr3 && g_kernel_cr3 != 0) {
        __asm__ volatile("mov %0, %%cr3" : : "r"(g_kernel_cr3) : "memory");
    }
    uint64_t* u_pml4 = (uint64_t*)(cr3 & PTE_ADDR);
    uint64_t* k_pml4 = g_kernel_cr3 ? (uint64_t*)(g_kernel_cr3 & PTE_ADDR) : 0;
    vm_destroy_level(u_pml4, k_pml4, 3);
    spin_unlock_irqrestore(&vm_lock, irq_flags);
    smp_tlb_shootdown(cr3, 0, 0);
}

static int is_addr_in_cr3_slot_locked(uint64_t cr3, uint64_t va) {
    uint64_t masked = cr3 & PTE_ADDR;
    if (!masked) return 0;
    for (int i = 0; i < USER_SLOTS; i++) {
        if (user_slot_used[i] && (slot_cr3[i] & PTE_ADDR) == masked) {
            uint64_t base = (uint64_t)slot_mem_base[i];
            uint64_t size = slot_mem_size[i];
            return (va >= base && va < base + size) ? 1 : 0;
        }
    }
    return 0;
}

static int ensure_private_pt_entry(uint64_t* u_tbl, uint64_t* k_tbl, uint64_t idx, int lvl, int clear_nx) {
    uint64_t ue = u_tbl[idx];
    if (!(ue & PTE_P)) return -1;

    if (lvl >= 1 && lvl <= 2 && (ue & PTE_PS)) {
        uint64_t* nt = split_large(ue, lvl);
        if (!nt) return -1;
        uint64_t flags = ((ue & 0xFFFULL) | (ue & PTE_NX)) & ~PTE_PS;
        if (clear_nx) flags &= ~PTE_NX;
        u_tbl[idx] = ((uint64_t)nt & PTE_ADDR) | flags;
        return 0;
    }

    if (lvl >= 1 && k_tbl && (k_tbl[idx] & PTE_P) && !(lvl <= 2 && (k_tbl[idx] & PTE_PS))) {
        uint64_t* u_child = (uint64_t*)(ue & PTE_ADDR);
        uint64_t* k_child = (uint64_t*)(k_tbl[idx] & PTE_ADDR);
        if (u_child == k_child) {
            uint64_t* nt = alloc_pt_page();
            if (!nt) return -1;
            for (int i = 0; i < 512; i++) nt[i] = u_child[i];
            uint64_t flags = (ue & 0xFFFULL) | (ue & PTE_NX);
            if (clear_nx) flags &= ~PTE_NX;
            u_tbl[idx] = ((uint64_t)nt & PTE_ADDR) | flags;
            return 0;
        }
    }

    if (lvl >= 1 && clear_nx && (ue & PTE_NX)) {
        u_tbl[idx] = ue & ~PTE_NX;
    }
    return 0;
}

static int vm_map_user_in_cr3_ex(uint64_t target_cr3, void* addr, uint64_t len, int exec, int allow_restore_slot) {
    if (len == 0) return 0;
    uint64_t irq_flags = spin_lock_irqsave(&vm_lock);
    uint64_t cr0, cur_cr3;
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    __asm__ volatile("mov %0, %%cr0" : : "r"(cr0 & ~(1ULL << 16)) : "memory");
    __asm__ volatile("mov %%cr3, %0" : "=r"(cur_cr3));
    uint64_t cr3 = target_cr3 ? target_cr3 : cur_cr3;
    int is_user_cr3 = (g_kernel_cr3 != 0 && (cr3 & PTE_ADDR) != (g_kernel_cr3 & PTE_ADDR));

    uint64_t a   = (uint64_t)addr & ~0xFFFULL;
    uint64_t end = (uint64_t)addr + len;
    int err = 0;

    for (; a < end; a += 4096) {
        uint64_t* t = (uint64_t*)(cr3 & PTE_ADDR);
        uint64_t* kt = (is_user_cr3 && g_kernel_cr3) ? (uint64_t*)(g_kernel_cr3 & PTE_ADDR) : 0;
        for (int lvl = 3; lvl >= 0; lvl--) {
            uint64_t idx = (a >> (12 + 9 * lvl)) & 0x1FF;
            uint64_t e = t[idx];

            if (lvl == 0) {
                if (!(e & PTE_P)) {
                    if (allow_restore_slot && is_user_cr3 && is_addr_in_cr3_slot_locked(cr3, a)) {
                        t[idx] = (a & PTE_ADDR) | PTE_P | PTE_RW | PTE_US | (exec ? 0ULL : PTE_NX);
                        break;
                    }
                    err = -1;
                    goto out;
                }
                e |= PTE_RW | PTE_US;
                e &= ~PTE_PROT_NONE;
                if (exec) e &= ~PTE_NX;
                else      e |= PTE_NX;
                t[idx] = e;
                break;
            }

            if (!(e & PTE_P)) { err = -1; goto out; }

            uint64_t* next_kt = 0;
            if (kt && (kt[idx] & PTE_P) && !(lvl <= 2 && (kt[idx] & PTE_PS))) {
                next_kt = (uint64_t*)(kt[idx] & PTE_ADDR);
            }
            if (ensure_private_pt_entry(t, kt, idx, lvl, exec) != 0) {
                err = -1;
                goto out;
            }
            e = t[idx] | PTE_RW | PTE_US;
            e &= ~PTE_PROT_NONE;
            if (exec) e &= ~PTE_NX;
            t[idx] = e;

            t = (uint64_t*)(e & PTE_ADDR);
            kt = (lvl <= 2 && (e & PTE_PS)) ? 0 : next_kt;
        }
    }
    if ((cr3 & PTE_ADDR) == (cur_cr3 & PTE_ADDR)) {
        __asm__ volatile("mov %%cr3, %%rax\n\tmov %%rax, %%cr3" ::: "rax", "memory");
    }

out:
    __asm__ volatile("mov %0, %%cr0" : : "r"(cr0) : "memory");
    spin_unlock_irqrestore(&vm_lock, irq_flags);
    return err;
}

static int vm_map_user_in_cr3(uint64_t target_cr3, void* addr, uint64_t len, int exec) {
    return vm_map_user_in_cr3_ex(target_cr3, addr, len, exec, 0);
}

int vm_map_user(void* addr, uint64_t len, int exec) {
    return vm_map_user_in_cr3_ex(0, addr, len, exec, 1);
}

int vm_unmap_range(uint64_t addr, uint64_t len) {
    if ((addr & 0xFFFULL) != 0 || len == 0) return -1;
    if (addr < 0x1000ULL || addr >= 0x0000800000000000ULL || len > 0x0000800000000000ULL - addr) return -1;
    uint64_t aligned_len = (len + 0xFFFULL) & ~0xFFFULL;
    if (aligned_len < len || addr + aligned_len > 0x0000800000000000ULL) return -1;

    uint64_t irq_flags = spin_lock_irqsave(&vm_lock);
    uint64_t cr0, cur_cr3;
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    __asm__ volatile("mov %0, %%cr0" : : "r"(cr0 & ~(1ULL << 16)) : "memory");
    __asm__ volatile("mov %%cr3, %0" : "=r"(cur_cr3));

    if (g_kernel_cr3 == 0 || (cur_cr3 & PTE_ADDR) == (g_kernel_cr3 & PTE_ADDR)) {
        __asm__ volatile("mov %0, %%cr0" : : "r"(cr0) : "memory");
        spin_unlock_irqrestore(&vm_lock, irq_flags);
        return -1;
    }

    uint64_t a = addr;
    uint64_t end = addr + aligned_len;
    int err = 0;

    for (; a < end; a += 4096) {
        uint64_t* u_tbl = (uint64_t*)(cur_cr3 & PTE_ADDR);
        uint64_t* k_tbl = (uint64_t*)(g_kernel_cr3 & PTE_ADDR);

        for (int lvl = 3; lvl >= 0; lvl--) {
            uint64_t idx = (a >> (12 + 9 * lvl)) & 0x1FF;
            uint64_t ue = u_tbl[idx];
            if (!(ue & PTE_P)) break;

            if (lvl == 0) {
                if ((ue & PTE_US) || (ue & PTE_PROT_NONE)) {
                    u_tbl[idx] = 0;
                    __asm__ volatile("invlpg (%0)" :: "r"(a) : "memory");
                }
                break;
            }

            if (lvl <= 2 && (ue & PTE_PS)) {
                if (!(ue & PTE_US) && !(ue & PTE_PROT_NONE)) {
                    break;
                }
                if (ensure_private_pt_entry(u_tbl, k_tbl, idx, lvl, 0) != 0) {
                    err = -1;
                    goto out;
                }
                ue = u_tbl[idx];
                u_tbl = (uint64_t*)(ue & PTE_ADDR);
                k_tbl = 0;
            } else {
                uint64_t* next_k = 0;
                if (k_tbl && (k_tbl[idx] & PTE_P) && !(lvl <= 2 && (k_tbl[idx] & PTE_PS))) {
                    next_k = (uint64_t*)(k_tbl[idx] & PTE_ADDR);
                }
                if (ensure_private_pt_entry(u_tbl, k_tbl, idx, lvl, 0) != 0) {
                    err = -1;
                    goto out;
                }
                ue = u_tbl[idx];
                u_tbl = (uint64_t*)(ue & PTE_ADDR);
                k_tbl = next_k;
            }
        }
    }

out:
    __asm__ volatile("mov %0, %%cr0" : : "r"(cr0) : "memory");
    spin_unlock_irqrestore(&vm_lock, irq_flags);
    if (err == 0) {
        smp_tlb_shootdown(cur_cr3, addr, aligned_len);
    }
    return err;
}

int vm_protect_user(uint64_t addr, uint64_t len, uint64_t prot) {
    if ((addr & 0xFFFULL) != 0 || len == 0) return -1;
    if (addr >= 0x0000800000000000ULL || len > 0x0000800000000000ULL - addr) return -1;
    uint64_t aligned_len = (len + 0xFFFULL) & ~0xFFFULL;
    if (aligned_len < len || addr + aligned_len > 0x0000800000000000ULL) return -1;

    uint64_t irq_flags = spin_lock_irqsave(&vm_lock);
    uint64_t cr0, cur_cr3;
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    __asm__ volatile("mov %0, %%cr0" : : "r"(cr0 & ~(1ULL << 16)) : "memory");
    __asm__ volatile("mov %%cr3, %0" : "=r"(cur_cr3));

    int allow_r = (prot & 1ULL) != 0; /* PROT_READ */
    int allow_w = (prot & 2ULL) != 0; /* PROT_WRITE */
    int allow_x = (prot & 4ULL) != 0; /* PROT_EXEC */
    int err = 0;

    uint64_t a = addr;
    uint64_t end = addr + aligned_len;
    int is_user_cr3 = (g_kernel_cr3 != 0 && (cur_cr3 & PTE_ADDR) != (g_kernel_cr3 & PTE_ADDR));
    for (; a < end; a += 4096) {
        uint64_t* t = (uint64_t*)(cur_cr3 & PTE_ADDR);
        uint64_t* kt = (is_user_cr3 && g_kernel_cr3) ? (uint64_t*)(g_kernel_cr3 & PTE_ADDR) : 0;
        for (int lvl = 3; lvl >= 0; lvl--) {
            uint64_t idx = (a >> (12 + 9 * lvl)) & 0x1FF;
            uint64_t e = t[idx];
            if (!(e & PTE_P)) { err = -1; goto out; }
            if (lvl >= 1 && lvl <= 2 && (e & PTE_PS)) {
                if (!(e & PTE_US) && !(e & PTE_PROT_NONE)) {
                    err = -1;
                    goto out;
                }
                if (ensure_private_pt_entry(t, kt, idx, lvl, allow_x) != 0) {
                    err = -1;
                    goto out;
                }
                e = t[idx];
                kt = 0;
            } else if (lvl == 0) {
                if (!(e & PTE_US) && !(e & PTE_PROT_NONE)) {
                    /* Не разрешаем изменять права ядерных страниц */
                    err = -1;
                    goto out;
                }
                if (!allow_r && !allow_w && !allow_x) {
                    e &= ~PTE_US;
                    e |= PTE_PROT_NONE;
                } else {
                    e |= PTE_US;
                    e &= ~PTE_PROT_NONE;
                }
                if (allow_w) e |= PTE_RW; else e &= ~PTE_RW;
                if (allow_x) e &= ~PTE_NX; else e |= PTE_NX;
                t[idx] = e;
                __asm__ volatile("invlpg (%0)" :: "r"(a) : "memory");
                break;
            } else {
                uint64_t* next_kt = 0;
                if (kt && (kt[idx] & PTE_P) && !(lvl <= 2 && (kt[idx] & PTE_PS))) {
                    next_kt = (uint64_t*)(kt[idx] & PTE_ADDR);
                }
                if (is_user_cr3) {
                    if (ensure_private_pt_entry(t, kt, idx, lvl, allow_x) != 0) {
                        err = -1;
                        goto out;
                    }
                    e = t[idx];
                } else if (allow_x && (e & PTE_NX)) {
                    e &= ~PTE_NX;
                    t[idx] = e;
                }
                kt = next_kt;
            }
            t = (uint64_t*)(e & PTE_ADDR);
        }
    }

out:
    __asm__ volatile("mov %0, %%cr0" : : "r"(cr0) : "memory");
    spin_unlock_irqrestore(&vm_lock, irq_flags);
    if (err == 0) {
        smp_tlb_shootdown(cur_cr3, addr, aligned_len);
    }
    return err;
}

#define PTE_PWT (1ULL << 3)
#define PTE_PCD (1ULL << 4)

int vm_map_mmio_user(uint64_t phys_addr, uint64_t len) {
    if (len == 0 || len > (64ULL * 1024 * 1024)) return -1;
    if (phys_addr < 0x80000000ULL) return -1;
    if (phys_addr > 0x0001000000000000ULL - len - 4095ULL) return -1;
    uint64_t irq_flags = spin_lock_irqsave(&vm_lock);
    uint64_t cr0, cur_cr3;
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    __asm__ volatile("mov %0, %%cr0" : : "r"(cr0 & ~(1ULL << 16)) : "memory");
    __asm__ volatile("mov %%cr3, %0" : "=r"(cur_cr3));

    uint64_t va = phys_addr & ~0xFFFULL;
    uint64_t pa = va;
    uint64_t end = (phys_addr + len + 4095ULL) & ~0xFFFULL;
    int err = 0;

    for (; va < end; va += 4096, pa += 4096) {
        uint64_t* t = (uint64_t*)(cur_cr3 & PTE_ADDR);
        for (int lvl = 3; lvl >= 1; lvl--) {
            uint64_t idx = (va >> (12 + 9 * lvl)) & 0x1FF;
            uint64_t e = t[idx];
            if (!(e & PTE_P)) {
                uint64_t* nt = alloc_pt_page();
                if (!nt) { err = -1; goto mmio_out; }
                e = (uint64_t)nt | PTE_P | PTE_RW | PTE_US;
                t[idx] = e;
            } else if (lvl <= 2 && (e & PTE_PS)) {
                uint64_t* nt = split_large(e, lvl);
                if (!nt) { err = -1; goto mmio_out; }
                e = (uint64_t)nt | PTE_P | PTE_RW | PTE_US;
                t[idx] = e;
            } else {
                t[idx] = e | PTE_RW | PTE_US;
            }
            t = (uint64_t*)(t[idx] & PTE_ADDR);
        }
        uint64_t idx0 = (va >> 12) & 0x1FF;
        t[idx0] = (pa & PTE_ADDR) | PTE_P | PTE_RW | PTE_US | PTE_PWT | PTE_PCD | PTE_NX;
    }
    __asm__ volatile("mov %%cr3, %%rax\n\tmov %%rax, %%cr3" ::: "rax", "memory");

mmio_out:
    __asm__ volatile("mov %0, %%cr0" : : "r"(cr0) : "memory");
    spin_unlock_irqrestore(&vm_lock, irq_flags);
    return err;
}

uint64_t vm_virt_to_phys(uint64_t va) {
    uint64_t irq_flags = spin_lock_irqsave(&vm_lock);
    uint64_t cur_cr3 = 0;
    __asm__ volatile("mov %%cr3, %0" : "=r"(cur_cr3));
    uint64_t* t = (uint64_t*)(cur_cr3 & PTE_ADDR);
    uint64_t phys = 0;
    for (int lvl = 3; lvl >= 0; lvl--) {
        uint64_t idx = (va >> (12 + 9 * lvl)) & 0x1FF;
        uint64_t e = t[idx];
        if (!(e & PTE_P)) break;
        if (lvl == 0) {
            phys = (e & PTE_ADDR) | (va & 0xFFFULL);
            break;
        }
        if (lvl <= 2 && (e & PTE_PS)) {
            uint64_t mask = (lvl == 2) ? 0x3FFFFFFFULL : 0x1FFFFFULL;
            phys = (e & PTE_ADDR & ~mask) | (va & mask);
            break;
        }
        t = (uint64_t*)(e & PTE_ADDR);
    }
    spin_unlock_irqrestore(&vm_lock, irq_flags);
    return phys;
}

static int vm_map_va_to_pa_in_cr3(uint64_t target_cr3, uint64_t va_start, uint64_t pa_start, uint64_t len, int exec) {
    uint64_t irq_flags = spin_lock_irqsave(&vm_lock);
    uint64_t cr0, cur_cr3;
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    __asm__ volatile("mov %0, %%cr0" : : "r"(cr0 & ~(1ULL << 16)) : "memory");
    __asm__ volatile("mov %%cr3, %0" : "=r"(cur_cr3));
    uint64_t cr3 = target_cr3 ? target_cr3 : cur_cr3;

    uint64_t va = va_start & ~0xFFFULL;
    uint64_t pa = pa_start & ~0xFFFULL;
    uint64_t end = (va_start + len + 4095ULL) & ~0xFFFULL;
    int err = 0;

    for (; va < end; va += 4096, pa += 4096) {
        uint64_t* t = (uint64_t*)(cr3 & PTE_ADDR);
        for (int lvl = 3; lvl >= 1; lvl--) {
            uint64_t idx = (va >> (12 + 9 * lvl)) & 0x1FF;
            uint64_t e = t[idx];
            if (!(e & PTE_P)) {
                uint64_t* nt = alloc_pt_page();
                if (!nt) { err = -1; goto out; }
                e = (uint64_t)nt | PTE_P | PTE_RW | PTE_US;
                t[idx] = e;
            } else if (lvl <= 2 && (e & PTE_PS)) {
                uint64_t* nt = split_large(e, lvl);
                if (!nt) { err = -1; goto out; }
                e = (uint64_t)nt | PTE_P | PTE_RW | PTE_US;
                t[idx] = e;
            } else {
                e |= PTE_RW | PTE_US;
                if (exec) e &= ~PTE_NX;
                t[idx] = e;
            }
            t = (uint64_t*)(t[idx] & PTE_ADDR);
        }
        uint64_t idx0 = (va >> 12) & 0x1FF;
        uint64_t flags = PTE_P | PTE_RW | PTE_US | (exec ? 0ULL : PTE_NX);
        t[idx0] = (pa & PTE_ADDR) | flags;
    }
    if (cr3 == cur_cr3) {
        __asm__ volatile("mov %%cr3, %%rax\n\tmov %%rax, %%cr3" ::: "rax", "memory");
    }

out:
    __asm__ volatile("mov %0, %%cr0" : : "r"(cr0) : "memory");
    spin_unlock_irqrestore(&vm_lock, irq_flags);
    return err;
}

static int alloc_user_slot(uint64_t total_size) {
    void* raw = 0;
    uint8_t* aligned = (uint8_t*)alloc_aligned_4k(total_size, &raw);
    if (!aligned) return -1;

    uint64_t flags = spin_lock_irqsave(&vm_lock);
    for (int i = 0; i < USER_SLOTS; i++) {
        if (!user_slot_used[i]) {
            user_slot_used[i] = 1;
            slot_raw_ptr[i] = raw;
            slot_mem_base[i] = aligned;
            slot_mem_size[i] = total_size;
            slot_elf_va_base[i] = 0;
            slot_elf_va_size[i] = 0;
            slot_cr3[i] = 0;
            slot_interp_raw[i] = 0;
            spin_unlock_irqrestore(&vm_lock, flags);
            return i;
        }
    }
    spin_unlock_irqrestore(&vm_lock, flags);
    free(raw);
    return -1;
}

static void free_user_slot(int slot) {
    if (slot < 0 || slot >= USER_SLOTS) return;
    uint64_t flags = spin_lock_irqsave(&vm_lock);
    void* raw = slot_raw_ptr[slot];
    void* iraw = slot_interp_raw[slot];
    uint64_t cr3 = slot_cr3[slot];
    user_slot_used[slot] = 0;
    slot_raw_ptr[slot] = 0;
    slot_mem_base[slot] = 0;
    slot_mem_size[slot] = 0;
    slot_elf_va_base[slot] = 0;
    slot_elf_va_size[slot] = 0;
    slot_cr3[slot] = 0;
    slot_interp_raw[slot] = 0;
    spin_unlock_irqrestore(&vm_lock, flags);
    if (cr3) vm_destroy_user_cr3(cr3);
    if (iraw) free(iraw);
    if (raw) free(raw);
}

static uint64_t setup_user_args_plx(uint8_t* mem, uint64_t total_size, const char* prog_name, const char* args) {
    uint64_t top = (uint64_t)(mem + total_size);
    char* str_area = (char*)(top - 512);
    int str_pos = 0;
    uint64_t argv_ptrs[MAX_CMD_ARGS + 1];
    int argc = 0;

    argv_ptrs[argc++] = (uint64_t)(str_area + str_pos);
    for (int i = 0; prog_name && prog_name[i] && str_pos < 500; i++) {
        str_area[str_pos++] = prog_name[i];
    }
    str_area[str_pos++] = '\0';

    if (args) {
        int i = 0;
        while (args[i] && argc < MAX_CMD_ARGS && str_pos < 500) {
            while (args[i] == ' ' || args[i] == '\t') i++;
            if (!args[i]) break;
            argv_ptrs[argc++] = (uint64_t)(str_area + str_pos);
            if (args[i] == '"') {
                i++;
                while (args[i] && args[i] != '"' && str_pos < 500) str_area[str_pos++] = args[i++];
                if (args[i] == '"') i++;
            } else {
                while (args[i] && args[i] != ' ' && args[i] != '\t' && str_pos < 500) str_area[str_pos++] = args[i++];
            }
            str_area[str_pos++] = '\0';
        }
    }
    argv_ptrs[argc] = 0;

    uint64_t sp = (uint64_t)str_area;
    sp -= (uint64_t)(argc + 1) * sizeof(uint64_t);
    sp &= ~15ULL;
    uint64_t* argv_arr = (uint64_t*)sp;
    for (int i = 0; i <= argc; i++) argv_arr[i] = argv_ptrs[i];

    sp -= 16;
    uint64_t* frame = (uint64_t*)sp;
    frame[0] = (uint64_t)argc;
    frame[1] = (uint64_t)argv_arr;
    return sp;
}

static uint64_t read_tsc_seed(void) {
    uint32_t lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}

static uint64_t setup_user_args_elf(uint8_t* mem, uint64_t total_size, const char* prog_name, const char* args,
                                    uint64_t phdr_addr, uint16_t phent, uint16_t phnum, uint64_t entry, uint64_t at_base) {
    uint64_t top = (uint64_t)(mem + total_size);
    char* str_area = (char*)(top - 1024);
    int str_pos = 0;
    uint64_t argv_ptrs[MAX_CMD_ARGS + 1];
    int argc = 0;

    argv_ptrs[argc++] = (uint64_t)(str_area + str_pos);
    for (int i = 0; prog_name && prog_name[i] && str_pos < 850; i++) str_area[str_pos++] = prog_name[i];
    str_area[str_pos++] = '\0';

    if (args) {
        int i = 0;
        while (args[i] && argc < MAX_CMD_ARGS && str_pos < 850) {
            while (args[i] == ' ' || args[i] == '\t') i++;
            if (!args[i]) break;
            argv_ptrs[argc++] = (uint64_t)(str_area + str_pos);
            if (args[i] == '"') {
                i++;
                while (args[i] && args[i] != '"' && str_pos < 850) str_area[str_pos++] = args[i++];
                if (args[i] == '"') i++;
            } else {
                while (args[i] && args[i] != ' ' && args[i] != '\t' && str_pos < 850) str_area[str_pos++] = args[i++];
            }
            str_area[str_pos++] = '\0';
        }
    }
    argv_ptrs[argc] = 0;

    const char* envs[3] = { "PATH=/:/apps/core:/system/bin", "HOME=/", "TERM=xterm-256color" };
    uint64_t env_ptrs[4];
    for (int e = 0; e < 3; e++) {
        env_ptrs[e] = (uint64_t)(str_area + str_pos);
        for (int k = 0; envs[e][k] && str_pos < 980; k++) str_area[str_pos++] = envs[e][k];
        str_area[str_pos++] = '\0';
    }
    env_ptrs[3] = 0;

    /* 16 случайных байт для AT_RANDOM (канарейка стека / arc4random) */
    uint8_t* rand_bytes = (uint8_t*)(top - 1040);
    uint64_t s = read_tsc_seed() ^ 0x9E3779B97F4A7C15ULL;
    for (int i = 0; i < 16; i++) {
        s ^= s << 13;
        s ^= s >> 7;
        s ^= s << 17;
        rand_bytes[i] = (uint8_t)(s & 0xFF);
    }

    uint64_t auxv[] = {
        AT_PHDR,   phdr_addr,
        AT_PHENT,  phent,
        AT_PHNUM,  phnum,
        AT_PAGESZ, 4096,
        AT_BASE,   at_base,
        AT_FLAGS,  0,
        AT_ENTRY,  entry,
        AT_UID,    0,
        AT_EUID,   0,
        AT_GID,    0,
        AT_EGID,   0,
        AT_CLKTCK, 100,
        AT_SECURE, 0,
        AT_RANDOM, (uint64_t)rand_bytes,
        AT_EXECFN, argv_ptrs[0],
        AT_NULL,   0
    };
    int auxv_qwords = (int)(sizeof(auxv) / sizeof(auxv[0]));

    int total_qwords = 1 + (argc + 1) + 4 + auxv_qwords;
    uint64_t sp = (uint64_t)rand_bytes - (uint64_t)(total_qwords * 8);
    sp &= ~15ULL;

    uint64_t* p = (uint64_t*)sp;
    *p++ = (uint64_t)argc;
    for (int i = 0; i <= argc; i++) *p++ = argv_ptrs[i];
    for (int i = 0; i < 4; i++) *p++ = env_ptrs[i];
    for (int i = 0; i < auxv_qwords; i++) *p++ = auxv[i];
    return sp;
}

static int elf64_calc_span(const uint8_t* raw, int raw_len, uint64_t* out_min_page, uint64_t* out_span) {
    if (raw_len < (int)sizeof(Elf64_Ehdr)) return -1;
    const Elf64_Ehdr* eh = (const Elf64_Ehdr*)raw;
    if (eh->e_magic != ELF_MAGIC || eh->e_class != 2 || eh->e_machine != EM_X86_64) return -2;
    if (eh->e_type != ET_DYN && eh->e_type != ET_EXEC) return -3;
    if (eh->e_phentsize < sizeof(Elf64_Phdr) || eh->e_phnum > 128) return -4;
    uint64_t ph_bytes = (uint64_t)eh->e_phnum * (uint64_t)eh->e_phentsize;
    if (eh->e_phoff > (uint64_t)raw_len || ph_bytes > (uint64_t)raw_len - eh->e_phoff) return -4;

    const Elf64_Phdr* phs = (const Elf64_Phdr*)(raw + eh->e_phoff);
    uint64_t min_va = (uint64_t)-1;
    uint64_t max_va = 0;
    for (uint16_t i = 0; i < eh->e_phnum; i++) {
        if (phs[i].p_type != PT_LOAD) continue;
        if (phs[i].p_filesz > phs[i].p_memsz) return -5;
        if (phs[i].p_vaddr > 0x00007FFFFFFFFFFFULL || phs[i].p_memsz > 0x0000800000000000ULL - phs[i].p_vaddr) return -5;
        if (eh->e_type == ET_EXEC && phs[i].p_vaddr < 0x1000ULL) return -5;
        if (phs[i].p_vaddr < min_va) min_va = phs[i].p_vaddr;
        if (phs[i].p_vaddr + phs[i].p_memsz > max_va) max_va = phs[i].p_vaddr + phs[i].p_memsz;
    }
    if (min_va == (uint64_t)-1 || max_va <= min_va) return -5;

    uint64_t min_page = min_va & ~0xFFFULL;
    uint64_t max_page = (max_va + 4095ULL) & ~0xFFFULL;
    if (max_page <= min_page || (max_page - min_page) > (128ULL * 1024 * 1024)) return -5;
    *out_min_page = min_page;
    *out_span = max_page - min_page;
    return 0;
}

static int load_elf64_into_slot(int slot, uint64_t target_cr3, const uint8_t* raw, int raw_len, uint8_t* mem, uint64_t mem_span,
                                uint64_t* out_entry, uint64_t* out_phdr,
                                uint16_t* out_phent, uint16_t* out_phnum,
                                Elf64_TlsInfo* out_tls, char* out_interp, int interp_max) {
    uint64_t min_page = 0, span = 0;
    int cr = elf64_calc_span(raw, raw_len, &min_page, &span);
    if (cr != 0 || span > mem_span) return cr ? cr : -6;

    const Elf64_Ehdr* eh = (const Elf64_Ehdr*)raw;
    const Elf64_Phdr* phs = (const Elf64_Phdr*)(raw + eh->e_phoff);

    uint64_t load_bias = (eh->e_type == ET_EXEC) ? 0ULL : ((uint64_t)mem - min_page);
    uint64_t phdr_va = 0;
    int has_pt_phdr = 0;

    if (out_interp && interp_max > 0) out_interp[0] = '\0';
    if (out_tls) {
        out_tls->has_tls = 0;
        out_tls->tls_vaddr = 0;
        out_tls->tls_phys = 0;
        out_tls->tls_filesz = 0;
        out_tls->tls_memsz = 0;
        out_tls->tls_align = 16;
    }

    for (uint16_t i = 0; i < eh->e_phnum; i++) {
        if (phs[i].p_type == PT_INTERP && out_interp && interp_max > 1) {
            if (phs[i].p_offset + phs[i].p_filesz <= (uint64_t)raw_len && phs[i].p_filesz > 0) {
                uint64_t ilen = phs[i].p_filesz;
                if (ilen >= (uint64_t)interp_max) ilen = (uint64_t)(interp_max - 1);
                for (uint64_t k = 0; k < ilen; k++) out_interp[k] = (char)raw[phs[i].p_offset + k];
                out_interp[ilen] = '\0';
            }
        } else if (phs[i].p_type == PT_PHDR) {
            phdr_va = load_bias + phs[i].p_vaddr;
            has_pt_phdr = 1;
        } else if (phs[i].p_type == PT_TLS && out_tls) {
            out_tls->has_tls = 1;
            out_tls->tls_vaddr = load_bias + phs[i].p_vaddr;
            out_tls->tls_phys = (eh->e_type == ET_EXEC)
                ? ((uint64_t)mem + (phs[i].p_vaddr - min_page))
                : (load_bias + phs[i].p_vaddr);
            out_tls->tls_filesz = phs[i].p_filesz;
            out_tls->tls_memsz = phs[i].p_memsz;
            out_tls->tls_align = phs[i].p_align > 16 ? phs[i].p_align : 16;
        }

        if (phs[i].p_type != PT_LOAD) continue;
        if (phs[i].p_offset > (uint64_t)raw_len || phs[i].p_filesz > (uint64_t)raw_len - phs[i].p_offset) return -7;
        if ((phs[i].p_vaddr - min_page) > mem_span || phs[i].p_filesz > mem_span - (phs[i].p_vaddr - min_page)) return -7;

        uint8_t* dst = (eh->e_type == ET_EXEC)
            ? (mem + (phs[i].p_vaddr - min_page))
            : (uint8_t*)(load_bias + phs[i].p_vaddr);
        const uint8_t* src = raw + phs[i].p_offset;
        for (uint64_t k = 0; k < phs[i].p_filesz; k++) dst[k] = src[k];

        if (!has_pt_phdr && phs[i].p_offset <= eh->e_phoff &&
            eh->e_phoff < phs[i].p_offset + phs[i].p_filesz) {
            phdr_va = load_bias + phs[i].p_vaddr + (eh->e_phoff - phs[i].p_offset);
        }
    }

    if (eh->e_type == ET_EXEC) {
        if (vm_map_va_to_pa_in_cr3(target_cr3, min_page, (uint64_t)mem, span, 1) != 0) return -8;
        slot_elf_va_base[slot] = min_page;
        slot_elf_va_size[slot] = span;
    }

    *out_entry = load_bias + eh->e_entry;
    *out_phdr  = phdr_va;
    *out_phent = eh->e_phentsize;
    *out_phnum = eh->e_phnum;
    return 0;
}

/* Начальный блок TLS (x86-64 Variant II: [tdata/tbss][TCB(self)]) */
static uint64_t init_elf_tls_block(const Elf64_TlsInfo* tls, uint64_t* heap_cursor) {
    if (!tls || !tls->has_tls || tls->tls_memsz == 0) return 0;

    uint64_t align = tls->tls_align;
    uint64_t tls_sz = (tls->tls_memsz + align - 1) & ~(align - 1);
    uint64_t base = (*heap_cursor + align - 1) & ~(align - 1);

    uint8_t* tls_data = (uint8_t*)base;
    const uint8_t* src = (const uint8_t*)(tls->tls_phys ? tls->tls_phys : tls->tls_vaddr);
    for (uint64_t i = 0; i < tls->tls_filesz; i++) tls_data[i] = src[i];
    for (uint64_t i = tls->tls_filesz; i < tls_sz; i++) tls_data[i] = 0;

    uint64_t tcb_addr = base + tls_sz;
    uint64_t* tcb = (uint64_t*)tcb_addr;
    tcb[0] = tcb_addr; /* %fs:0 -> указатель на себя */
    for (int i = 1; i < 8; i++) tcb[i] = 0;

    *heap_cursor = ((tcb_addr + 64) + 4095ULL) & ~4095ULL;
    return tcb_addr;
}

static int px_err(const char* msg, int x, int y) {
    printf(msg, x, y, 255, 80, 80, 255);
    return 1;
}

static int read_exec_file_dynamic(const char* path, uint8_t** out_buf) {
    uint64_t probe = PX_MAX_LOAD_PROBE;
    uint8_t* buf = 0;
    while (probe >= 64 * 1024) {
        buf = (uint8_t*)malloc((unsigned long)probe);
        if (buf) break;
        if (probe > 4 * 1024 * 1024) probe -= 2 * 1024 * 1024;
        else probe >>= 1;
    }
    if (!buf) return -2;

    int n = ext4_read_file_to_buffer(path, buf, (uint32_t)probe);
    if (n < 0) {
        free(buf);
        return -3;
    }
    shrink_alloc(buf, (unsigned long)(n + 64));
    *out_buf = buf;
    return n;
}

static int spawn_from_raw(const char* name, const char* path, const char* args,
                          const uint8_t* raw, int n, int* out_slot, int parent_tid,
                          int override_creds, uint32_t ov_uid, uint32_t ov_gid) {
    uint32_t magic = (n >= 4) ? *(const uint32_t*)raw : 0;
    uint64_t image_bytes = 0;
    int is_elf = (magic == ELF_MAGIC);

    if (is_elf) {
        uint64_t mp = 0, sp = 0;
        if (elf64_calc_span(raw, n, &mp, &sp) != 0) return -4;
        image_bytes = sp;
    } else {
        if (n < (int)sizeof(PlxHeader)) return -3;
        const PlxHeader* h = (const PlxHeader*)raw;
        if (h->magic != PLX_MAGIC || h->entry >= (uint32_t)n || h->mem_size > (64U * 1024U * 1024U)) return -4;
        image_bytes = h->mem_size > (uint32_t)n ? (uint64_t)h->mem_size : (uint64_t)n;
    }

    image_bytes = (image_bytes + 4095ULL) & ~4095ULL;
    uint64_t heap_res = USER_HEAP_RESERVE;
    uint64_t total_size = 0;
    int slot = -1;
    while (heap_res >= 2 * 1024 * 1024) {
        total_size = image_bytes + heap_res + USER_STACK;
        slot = alloc_user_slot(total_size);
        if (slot >= 0) break;
        heap_res -= 2 * 1024 * 1024;
    }
    if (slot < 0) return -2;
    uint8_t* mem = slot_mem_base[slot];
    memset(mem, 0, (unsigned long)image_bytes);
    memset(mem + image_bytes + heap_res, 0, (unsigned long)USER_STACK);
    memset(mem + image_bytes, 0, 16384);

    uint64_t entry_addr = 0;
    uint64_t user_rsp = 0;
    uint64_t initial_fs = 0;
    uint64_t heap_start = (uint64_t)mem + image_bytes;
    uint64_t heap_end   = (uint64_t)mem + image_bytes + heap_res;
    uint64_t proc_cr3 = 0;
    if (is_elf) {
        proc_cr3 = vm_create_user_cr3();
        if (!proc_cr3) {
            free_user_slot(slot);
            return -5;
        }
        uint64_t phdr_addr = 0;
        uint16_t phent = 0, phnum = 0;
        Elf64_TlsInfo tls_info;
        char interp_path[128];
        slot_cr3[slot] = proc_cr3;
        if (load_elf64_into_slot(slot, proc_cr3, raw, n, mem, image_bytes, &entry_addr, &phdr_addr, &phent, &phnum, &tls_info, interp_path, sizeof(interp_path)) != 0) {
            free_user_slot(slot);
            return -4;
        }
        uint64_t init_heap_map = (heap_res > 16384) ? 16384 : heap_res;
        if (vm_map_user_in_cr3(proc_cr3, mem, image_bytes, 1) != 0 ||
            vm_map_user_in_cr3(proc_cr3, mem + image_bytes, init_heap_map, 0) != 0 ||
            vm_map_user_in_cr3(proc_cr3, mem + image_bytes + heap_res, USER_STACK, 0) != 0) {
            free_user_slot(slot);
            return -5;
        }
        uint64_t at_base = 0;
        uint64_t main_entry = entry_addr;
        if (interp_path[0] != '\0') {
            uint8_t* iraw = (uint8_t*)malloc(4 * 1024 * 1024);
            if (iraw) {
                int in = ext4_read_file_to_buffer(interp_path, iraw, 4 * 1024 * 1024);
                uint64_t imin = 0, ispan = 0;
                if (in > 0 && elf64_calc_span(iraw, in, &imin, &ispan) == 0 && ispan > 0) {
                    void* ialloc_raw = 0;
                    uint8_t* imem = (uint8_t*)alloc_aligned_4k(ispan, &ialloc_raw);
                    if (imem) {
                        memset(imem, 0, (unsigned long)ispan);
                        uint64_t ientry = 0, iphdr = 0;
                        uint16_t iphent = 0, iphnum = 0;
                        if (load_elf64_into_slot(slot, proc_cr3, iraw, in, imem, ispan, &ientry, &iphdr, &iphent, &iphnum, 0, 0, 0) == 0 &&
                            vm_map_user_in_cr3(proc_cr3, imem, ispan, 1) == 0) {
                            slot_interp_raw[slot] = ialloc_raw;
                            ialloc_raw = 0;
                            at_base = (uint64_t)imem;
                            entry_addr = ientry;
                        }
                        if (ialloc_raw) free(ialloc_raw);
                    }
                }
                free(iraw);
            }
        }
        if (interp_path[0] != '\0' && at_base == 0) {
            free_user_slot(slot);
            return -9;
        }
        initial_fs = init_elf_tls_block(&tls_info, &heap_start);
        user_rsp = setup_user_args_elf(mem, total_size, path, args, phdr_addr, phent, phnum, main_entry, at_base);
    } else {
        const PlxHeader* h = (const PlxHeader*)raw;
        memcpy(mem, raw, (unsigned long)n);
        proc_cr3 = vm_create_user_cr3();
        if (!proc_cr3) {
            free_user_slot(slot);
            return -5;
        }
        slot_cr3[slot] = proc_cr3;
        if (vm_map_user_in_cr3(proc_cr3, mem, image_bytes, 1) != 0 ||
            vm_map_user_in_cr3(proc_cr3, mem + image_bytes, heap_res, 0) != 0 ||
            vm_map_user_in_cr3(proc_cr3, mem + image_bytes + heap_res, USER_STACK, 0) != 0) {
            free_user_slot(slot);
            return -5;
        }
        entry_addr = (uint64_t)(mem + h->entry);
        user_rsp = setup_user_args_plx(mem, total_size, path, args);
    }

    int tid = sched_spawn_user(name, entry_addr, user_rsp, (uint64_t)mem, total_size);
    if (tid < 0) {
        free_user_slot(slot);
        return -6;
    }
    sched_set_task_cr3(tid, proc_cr3);
    int ptid = parent_tid >= 0 ? parent_tid : sched_current_tid();
    if (override_creds) {
        posix_set_task_creds(tid, ov_uid, ov_gid, ptid);
    } else {
        posix_inherit_creds(ptid, tid);
    }
    sched_set_user_heap(tid, heap_start, heap_end);
    sched_set_task_exe_path(tid, path);
    if (initial_fs != 0) sched_set_task_fs_base(tid, initial_fs);
    *out_slot = slot;
    return tid;
}

void exec_register_task_slot(int tid, int slot);
void exec_release_task_slot(int tid);

int px_run_mode(const char* name, int x, int y, int background) {
    if (name[0] == '\0') return px_err("Usage: ./<program>", x, y);

    char path[300];
    int j = 0;
    if (name[0] != '/') path[j++] = '/';
    for (int k = 0; name[k] != '\0' && j < 298; k++) path[j++] = name[k];
    path[j] = '\0';

    uint8_t* raw = 0;
    int n = read_exec_file_dynamic(path, &raw);
    if (n < 0) return px_err("./: no such file or out of memory", x, y);

    if (!background) sys_out_begin(x, y);

    int slot = -1;
    int tid = spawn_from_raw(name, path, 0, raw, n, &slot, sched_current_tid(), 0, 0, 0);
    free(raw);
    if (tid < 0) return px_err("./: failed to load executable (PLX0 or ELF64)", x, y);

    if (background) {
        printf("Started in background", x, y, 0, 255, 100, 255);
        return 1;
    }

    exec_register_task_slot(tid, slot);
    uint64_t code = sched_wait(tid);
    exec_release_task_slot(tid);

    int lines = sys_out_lines();
    if ((uint32_t)code != 0) {
        printf("exit code:", x, y + lines * 20, 255, 255, 0, 255);
        print_hex((uint32_t)code, x + 110, y + lines * 20);
        lines++;
    }
    return lines;
}

int px_run(const char* name, int x, int y) {
    return px_run_mode(name, x, y, 0);
}

static int tid_to_slot_plus1[MAX_TASKS];

static void exec_dbg_str(const char* s) {
    while (s && *s) { uint8_t b = (uint8_t)*s++; __asm__ volatile("outb %0, %1" :: "a"(b), "Nd"((uint16_t)0x3F8)); }
}
static void exec_dbg_int(int64_t v) {
    char b[24]; int i = 0;
    if (v < 0) { exec_dbg_str("-"); v = -v; }
    if (v == 0) { exec_dbg_str("0"); return; }
    while (v > 0 && i < 23) { b[i++] = (char)('0' + (v % 10)); v /= 10; }
    while (i > 0) { char c[2] = { b[--i], 0 }; exec_dbg_str(c); }
}

static int px_spawn_args_parent(const char* name, const char* args, int parent_tid,
                                int override_creds, uint32_t ov_uid, uint32_t ov_gid) {
    if (!name || name[0] == '\0') return -1;
    exec_dbg_str("[exec] worker "); exec_dbg_str(name);
    exec_dbg_str(" ov="); exec_dbg_int(override_creds);
    exec_dbg_str(" uid="); exec_dbg_int((int64_t)ov_uid);
    exec_dbg_str("\n");

    char path[300];
    int j = 0;
    if (name[0] != '/') path[j++] = '/';
    for (int k = 0; name[k] != '\0' && j < 298; k++) path[j++] = name[k];
    path[j] = '\0';

    uint8_t* raw = 0;
    int n = read_exec_file_dynamic(path, &raw);
    if (n < 0) {
        const char* msg = "[exec] read failed: ";
        while (*msg) { uint8_t b = (uint8_t)*msg++; __asm__ volatile("outb %0, %1" :: "a"(b), "Nd"((uint16_t)0x3F8)); }
        const char* p = path;
        while (*p) { uint8_t b = (uint8_t)*p++; __asm__ volatile("outb %0, %1" :: "a"(b), "Nd"((uint16_t)0x3F8)); }
        __asm__ volatile("outb %0, %1" :: "a"((uint8_t)'\n'), "Nd"((uint16_t)0x3F8));
        return n;
    }

    int slot = -1;
    int tid = spawn_from_raw(name, path, args, raw, n, &slot, parent_tid, override_creds, ov_uid, ov_gid);
    free(raw);
    if (tid < 0) {
        const char* hex = "0123456789ABCDEF";
        const char* msg = "[exec] spawn_from_raw err=";
        while (*msg) {
            uint8_t b = (uint8_t)*msg++;
            __asm__ volatile("outb %0, %1" :: "a"(b), "Nd"((uint16_t)0x3F8));
        }
        uint64_t code = (uint64_t)(-tid);
        for (int sh = 12; sh >= 0; sh -= 4) {
            uint8_t c = (uint8_t)hex[(code >> sh) & 0xF];
            __asm__ volatile("outb %0, %1" :: "a"(c), "Nd"((uint16_t)0x3F8));
        }
        const char* msg2 = " n=0x";
        while (*msg2) {
            uint8_t b = (uint8_t)*msg2++;
            __asm__ volatile("outb %0, %1" :: "a"(b), "Nd"((uint16_t)0x3F8));
        }
        for (int sh = 28; sh >= 0; sh -= 4) {
            uint8_t c = (uint8_t)hex[((uint32_t)n >> sh) & 0xF];
            __asm__ volatile("outb %0, %1" :: "a"(c), "Nd"((uint16_t)0x3F8));
        }
        __asm__ volatile("outb %0, %1" :: "a"((uint8_t)'\n'), "Nd"((uint16_t)0x3F8));
        return tid;
    }

    exec_register_task_slot(tid, slot);
    exec_dbg_str("[exec] ok tid="); exec_dbg_int((int64_t)tid); exec_dbg_str("\n");
    return tid;
}

int px_spawn_args(const char* name, const char* args) {
    return px_spawn_args_parent(name, args, sched_current_tid(), 0, 0, 0);
}

int px_spawn(const char* name) {
    return px_spawn_args(name, 0);
}

int px_spawn_from_memory(const char* name, const uint8_t* raw, int raw_len, const char* args) {
    if (!name || !raw || raw_len <= 0) return -1;
    int slot = -1;
    int tid = spawn_from_raw(name, name, args, raw, raw_len, &slot, sched_current_tid(), 0, 0, 0);
    exec_register_task_slot(tid, slot);
    return tid;
}

uint64_t px_wait(int tid) {
    uint64_t code = sched_wait(tid);
    exec_release_task_slot(tid);
    return code;
}

typedef struct {
    char     path[300];
    char     args[512];
    int      has_args;
    int      parent_tid;
    int      override_creds;
    uint32_t ov_uid;
    uint32_t ov_gid;
} SpawnAsyncReq;

#define SPAWN_Q_CAP 16
static SpawnAsyncReq spawn_q[SPAWN_Q_CAP];
static volatile int spawn_q_head = 0;
static volatile int spawn_q_tail = 0;
static volatile int spawn_worker_tid = -1;
static spinlock_t spawn_q_lock = SPINLOCK_INIT;

static void spawn_async_worker(uint64_t arg) {
    (void)arg;
    for (;;) {
        SpawnAsyncReq req;
        int has = 0;
        uint64_t flags = spin_lock_irqsave(&spawn_q_lock);
        if (spawn_q_head != spawn_q_tail) {
            req = spawn_q[spawn_q_tail];
            spawn_q_tail = (spawn_q_tail + 1) % SPAWN_Q_CAP;
            has = 1;
        }
        spin_unlock_irqrestore(&spawn_q_lock, flags);
        if (has) {
            px_spawn_args_parent(req.path, req.has_args ? req.args : 0, req.parent_tid, req.override_creds, req.ov_uid, req.ov_gid);
        } else {
            sched_prepare_block_current();
            flags = spin_lock_irqsave(&spawn_q_lock);
            int empty = (spawn_q_head == spawn_q_tail);
            spin_unlock_irqrestore(&spawn_q_lock, flags);
            if (empty) {
                sched_block_current();
            }
        }
    }
}

static int px_spawn_async_internal(const char* path, const char* args,
                                   int override_creds, uint32_t ov_uid, uint32_t ov_gid) {
    if (!path || !path[0]) return -1;
    uint64_t flags = spin_lock_irqsave(&spawn_q_lock);
    if (spawn_worker_tid < 0) {
        int ktid = sched_spawn_kthread("spawn_worker", spawn_async_worker, 0);
        if (ktid < 0) {
            spin_unlock_irqrestore(&spawn_q_lock, flags);
            return -1;
        }
        spawn_worker_tid = ktid;
    }
    int next = (spawn_q_head + 1) % SPAWN_Q_CAP;
    if (next == spawn_q_tail) {
        spin_unlock_irqrestore(&spawn_q_lock, flags);
        return -1;
    }
    SpawnAsyncReq* req = &spawn_q[spawn_q_head];
    req->parent_tid = sched_current_tid();
    req->override_creds = override_creds;
    req->ov_uid = ov_uid;
    req->ov_gid = ov_gid;
    int i = 0;
    while (path[i] && i < 299) { req->path[i] = path[i]; i++; }
    req->path[i] = '\0';
    req->has_args = 0;
    req->args[0] = '\0';
    if (args && args[0]) {
        int j = 0;
        while (args[j] && j < 511) { req->args[j] = args[j]; j++; }
        req->args[j] = '\0';
        req->has_args = 1;
    }
    spawn_q_head = next;
    int wtid = spawn_worker_tid;
    spin_unlock_irqrestore(&spawn_q_lock, flags);
    sched_wake_task(wtid);
    return 0;
}

int px_spawn_async(const char* path, const char* args) {
    return px_spawn_async_internal(path, args, 0, 0, 0);
}

int px_spawn_async_as(const char* path, const char* args, uint32_t uid, uint32_t gid) {
    return px_spawn_async_internal(path, args, 1, uid, gid);
}

int vm_demand_map_page(uint64_t target_cr3, uint64_t fault_va) {
    uint64_t page_va = fault_va & ~0xFFFULL;
    if (page_va < 0x1000) return 0;

    uint64_t irq_flags = spin_lock_irqsave(&vm_lock);
    uint64_t cur_cr3;
    __asm__ volatile("mov %%cr3, %0" : "=r"(cur_cr3));
    uint64_t cr3 = target_cr3 ? target_cr3 : cur_cr3;
    uint64_t* t = (uint64_t*)(cr3 & PTE_ADDR);
    int already_user = 0;
    for (int lvl = 3; lvl >= 0; lvl--) {
        uint64_t idx = (page_va >> (12 + 9 * lvl)) & 0x1FF;
        uint64_t e = t[idx];
        if (!(e & PTE_P)) break;
        if (lvl == 0 || (e & PTE_PS)) {
            if (e & PTE_US) already_user = 1;
            break;
        }
        t = (uint64_t*)(e & PTE_ADDR);
    }
    spin_unlock_irqrestore(&vm_lock, irq_flags);
    if (already_user) return 0;

    if (vm_map_user_in_cr3_ex(cr3, (void*)page_va, 4096, 0, 0) != 0) return 0;
    return 1;
}

int vm_fork_prepare(int parent_tid, uint64_t* out_cr3, uint64_t* out_mem_base, uint64_t* out_mem_size, int* out_slot) {
    if (parent_tid < 0 || parent_tid >= MAX_TASKS) return -1;
    int pslot = tid_to_slot_plus1[parent_tid] - 1;
    if (pslot < 0 || pslot >= USER_SLOTS || !user_slot_used[pslot]) return -1;

    uint64_t p_base = (uint64_t)slot_mem_base[pslot];
    uint64_t p_size = slot_mem_size[pslot];
    uint64_t p_ebase = slot_elf_va_base[pslot];
    uint64_t p_esize = slot_elf_va_size[pslot];

    int cslot = alloc_user_slot(p_size);
    if (cslot < 0) return -1;

    uint64_t child_cr3 = vm_create_user_cr3();
    if (!child_cr3) {
        free_user_slot(cslot);
        return -1;
    }
    slot_cr3[cslot] = child_cr3;

    uint8_t* cmem = slot_mem_base[cslot];
    memcpy(cmem, (const void*)p_base, (unsigned long)p_size);

    if (p_esize > 0) {
        slot_elf_va_base[cslot] = p_ebase;
        slot_elf_va_size[cslot] = p_esize;
        if (vm_map_va_to_pa_in_cr3(child_cr3, p_ebase, (uint64_t)cmem, p_esize, 1) != 0) {
            free_user_slot(cslot);
            return -1;
        }
        uint64_t tail_off = p_esize;
        if (p_size > tail_off) {
            if (vm_map_va_to_pa_in_cr3(child_cr3, p_base + tail_off, (uint64_t)cmem + tail_off, p_size - tail_off, 1) != 0) {
                free_user_slot(cslot);
                return -1;
            }
        }
    } else {
        if (vm_map_va_to_pa_in_cr3(child_cr3, p_base, (uint64_t)cmem, p_size, 1) != 0) {
            free_user_slot(cslot);
            return -1;
        }
    }

    *out_cr3 = child_cr3;
    *out_mem_base = p_base;
    *out_mem_size = p_size;
    *out_slot = cslot;
    return 0;
}

void exec_register_task_slot(int tid, int slot) {
    if (tid >= 0 && tid < MAX_TASKS) {
        uint64_t flags = spin_lock_irqsave(&vm_lock);
        tid_to_slot_plus1[tid] = slot + 1;
        spin_unlock_irqrestore(&vm_lock, flags);
    }
}

void exec_release_task_slot(int tid) {
    if (tid < 0 || tid >= MAX_TASKS) return;
    uint64_t flags = spin_lock_irqsave(&vm_lock);
    int slot_p1 = tid_to_slot_plus1[tid];
    tid_to_slot_plus1[tid] = 0;
    spin_unlock_irqrestore(&vm_lock, flags);
    if (slot_p1 > 0) {
        free_user_slot(slot_p1 - 1);
    }
}
