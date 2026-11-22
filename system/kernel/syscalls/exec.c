#include <stdint.h>
#include "../kernel/kernel.h"

#define PX_MAX         (2 * 1024 * 1024) /* до 2 МБ на образ + brk/mmap */
#define USER_STACK     (64 * 1024)       /* 64 КБ стек программы         */
#define TASK_SLOT_SIZE (PX_MAX + USER_STACK)
#define USER_SLOTS     16
#define MAX_CMD_ARGS   16

#define ELF_MAGIC 0x464C457Fu /* "\x7FELF" */
#define ET_EXEC   2
#define ET_DYN    3
#define EM_X86_64 62
#define PT_LOAD   1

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

static uint8_t user_slots[USER_SLOTS][TASK_SLOT_SIZE] __attribute__((aligned(4096)));
static uint8_t user_slot_used[USER_SLOTS];
static uint8_t elf_raw_buf[PX_MAX] __attribute__((aligned(4096)));
static spinlock_t vm_lock = SPINLOCK_INIT;

int user_ptr_ok(uint64_t ptr, uint64_t len) {
    uint64_t base = 0, size = 0;
    if (!sched_current_user_bounds(&base, &size)) return 0;
    if (len > size || ptr < base) return 0;
    return ptr - base <= size - len;
}

#define PTE_P     1ULL
#define PTE_RW    2ULL
#define PTE_US    4ULL
#define PTE_PS    0x80ULL
#define PTE_NX    (1ULL << 63)
#define PTE_ADDR  0x000FFFFFFFFFF000ULL

#define PT_POOL   128
static uint64_t pt_pool[PT_POOL][512] __attribute__((aligned(4096)));
static int pt_pool_used;

static uint64_t* split_large(uint64_t e, int lvl) {
    if (pt_pool_used >= PT_POOL) return 0;
    uint64_t* t = pt_pool[pt_pool_used++];

    uint64_t base  = e & (lvl == 2 ? 0x000FFFFFC0000000ULL : 0x000FFFFFFFE00000ULL);
    uint64_t step  = (lvl == 2) ? (1ULL << 21) : 4096;
    uint64_t flags = (e & 0xFFF) | (e & PTE_NX);
    if (lvl == 1) flags &= ~PTE_PS;

    for (uint64_t i = 0; i < 512; i++) t[i] = (base + i * step) | flags;
    return t;
}

int vm_map_user(void* addr, uint64_t len, int exec) {
    uint64_t irq_flags = spin_lock_irqsave(&vm_lock);
    uint64_t cr0, cr3;
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    __asm__ volatile("mov %0, %%cr0" : : "r"(cr0 & ~(1ULL << 16)) : "memory");
    __asm__ volatile("mov %%cr3, %0" : "=r"(cr3));

    uint64_t a   = (uint64_t)addr & ~0xFFFULL;
    uint64_t end = (uint64_t)addr + len;
    int err = 0;

    for (; a < end; a += 4096) {
        uint64_t* t = (uint64_t*)(cr3 & PTE_ADDR);
        for (int lvl = 3; lvl >= 0; lvl--) {
            uint64_t idx = (a >> (12 + 9 * lvl)) & 0x1FF;
            uint64_t e = t[idx];
            if (!(e & PTE_P)) { err = -1; goto out; }

            if (lvl >= 1 && lvl <= 2 && (e & PTE_PS)) {
                uint64_t* nt = split_large(e, lvl);
                if (!nt) { err = -1; goto out; }
                e = (uint64_t)nt | PTE_P | PTE_RW | PTE_US;
            } else {
                e |= PTE_RW | PTE_US;
                if (exec) e &= ~PTE_NX;
            }
            t[idx] = e;

            if (lvl == 0) break;
            t = (uint64_t*)(e & PTE_ADDR);
        }
    }
    __asm__ volatile("mov %%cr3, %%rax\n\tmov %%rax, %%cr3" ::: "rax", "memory");

out:
    __asm__ volatile("mov %0, %%cr0" : : "r"(cr0) : "memory");
    spin_unlock_irqrestore(&vm_lock, irq_flags);
    return err;
}

static int alloc_user_slot(void) {
    uint64_t flags = spin_lock_irqsave(&vm_lock);
    for (int i = 0; i < USER_SLOTS; i++) {
        if (!user_slot_used[i]) {
            user_slot_used[i] = 1;
            spin_unlock_irqrestore(&vm_lock, flags);
            return i;
        }
    }
    spin_unlock_irqrestore(&vm_lock, flags);
    return -1;
}

static void free_user_slot(int slot) {
    if (slot < 0 || slot >= USER_SLOTS) return;
    uint64_t flags = spin_lock_irqsave(&vm_lock);
    user_slot_used[slot] = 0;
    spin_unlock_irqrestore(&vm_lock, flags);
}

static uint64_t setup_user_args_plx(uint8_t* mem, const char* prog_name, const char* args) {
    uint64_t top = (uint64_t)(mem + TASK_SLOT_SIZE);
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

/* System V AMD64 ABI стек для Linux ELF64 (_start ожидает [rsp]=argc, [rsp+8]=argv[0]...) */
static uint64_t setup_user_args_elf(uint8_t* mem, const char* prog_name, const char* args,
                                    uint64_t phdr_addr, uint16_t phent, uint16_t phnum, uint64_t entry) {
    uint64_t top = (uint64_t)(mem + TASK_SLOT_SIZE);
    char* str_area = (char*)(top - 1024);
    int str_pos = 0;
    uint64_t argv_ptrs[MAX_CMD_ARGS + 1];
    int argc = 0;

    argv_ptrs[argc++] = (uint64_t)(str_area + str_pos);
    for (int i = 0; prog_name && prog_name[i] && str_pos < 900; i++) str_area[str_pos++] = prog_name[i];
    str_area[str_pos++] = '\0';

    if (args) {
        int i = 0;
        while (args[i] && argc < MAX_CMD_ARGS && str_pos < 900) {
            while (args[i] == ' ' || args[i] == '\t') i++;
            if (!args[i]) break;
            argv_ptrs[argc++] = (uint64_t)(str_area + str_pos);
            if (args[i] == '"') {
                i++;
                while (args[i] && args[i] != '"' && str_pos < 900) str_area[str_pos++] = args[i++];
                if (args[i] == '"') i++;
            } else {
                while (args[i] && args[i] != ' ' && args[i] != '\t' && str_pos < 900) str_area[str_pos++] = args[i++];
            }
            str_area[str_pos++] = '\0';
        }
    }
    argv_ptrs[argc] = 0;

    const char* envs[3] = { "PATH=/:/system/bin", "HOME=/", "TERM=linux" };
    uint64_t env_ptrs[4];
    for (int e = 0; e < 3; e++) {
        env_ptrs[e] = (uint64_t)(str_area + str_pos);
        for (int k = 0; envs[e][k] && str_pos < 1010; k++) str_area[str_pos++] = envs[e][k];
        str_area[str_pos++] = '\0';
    }
    env_ptrs[3] = 0;

    uint64_t auxv[16] = {
        3, phdr_addr,  /* AT_PHDR */
        4, phent,      /* AT_PHENT */
        5, phnum,      /* AT_PHNUM */
        6, 4096,       /* AT_PAGESZ */
        9, entry,      /* AT_ENTRY */
        11, 0,         /* AT_UID */
        13, 0,         /* AT_GID */
        0, 0           /* AT_NULL */
    };

    int total_qwords = 1 + (argc + 1) + 4 + 16;
    uint64_t sp = (uint64_t)str_area - (uint64_t)(total_qwords * 8);
    sp &= ~15ULL;

    uint64_t* p = (uint64_t*)sp;
    *p++ = (uint64_t)argc;
    for (int i = 0; i <= argc; i++) *p++ = argv_ptrs[i];
    for (int i = 0; i < 4; i++) *p++ = env_ptrs[i];
    for (int i = 0; i < 16; i++) *p++ = auxv[i];
    return sp;
}

static int load_elf64_into_slot(const uint8_t* raw, int raw_len, uint8_t* mem,
                                uint64_t* out_entry, uint64_t* out_phdr,
                                uint16_t* out_phent, uint16_t* out_phnum) {
    if (raw_len < (int)sizeof(Elf64_Ehdr)) return -1;
    const Elf64_Ehdr* eh = (const Elf64_Ehdr*)raw;
    if (eh->e_magic != ELF_MAGIC || eh->e_class != 2 || eh->e_machine != EM_X86_64) return -2;
    if (eh->e_type != ET_DYN && eh->e_type != ET_EXEC) return -3;
    if (eh->e_phoff + (uint64_t)eh->e_phnum * eh->e_phentsize > (uint64_t)raw_len) return -4;

    const Elf64_Phdr* phs = (const Elf64_Phdr*)(raw + eh->e_phoff);
    uint64_t min_va = (uint64_t)-1;
    uint64_t max_va = 0;
    for (uint16_t i = 0; i < eh->e_phnum; i++) {
        if (phs[i].p_type != PT_LOAD) continue;
        if (phs[i].p_vaddr < min_va) min_va = phs[i].p_vaddr;
        if (phs[i].p_vaddr + phs[i].p_memsz > max_va) max_va = phs[i].p_vaddr + phs[i].p_memsz;
    }
    if (min_va == (uint64_t)-1 || max_va <= min_va) return -5;
    if (max_va - min_va > PX_MAX - 256 * 1024) return -6; /* оставляем минимум 256 КБ под brk/mmap */

    for (uint32_t i = 0; i < TASK_SLOT_SIZE; i++) mem[i] = 0;

    uint64_t load_bias = (uint64_t)mem - min_va;
    for (uint16_t i = 0; i < eh->e_phnum; i++) {
        if (phs[i].p_type != PT_LOAD) continue;
        if (phs[i].p_offset + phs[i].p_filesz > (uint64_t)raw_len) return -7;
        uint8_t* dst = (uint8_t*)(load_bias + phs[i].p_vaddr);
        const uint8_t* src = raw + phs[i].p_offset;
        for (uint64_t k = 0; k < phs[i].p_filesz; k++) dst[k] = src[k];
    }

    *out_entry = load_bias + eh->e_entry;
    *out_phdr  = load_bias + min_va + eh->e_phoff;
    *out_phent = eh->e_phentsize;
    *out_phnum = eh->e_phnum;
    return 0;
}

static int px_err(const char* msg, int x, int y) {
    printf(msg, x, y, 255, 80, 80, 255);
    return 1;
}

static int spawn_loaded(const char* name, const char* path, const char* args, int slot, uint8_t* mem, int n) {
    uint64_t entry_addr = 0;
    uint64_t user_rsp = 0;

    uint32_t magic = (n >= 4) ? *(const uint32_t*)mem : 0;
    if (magic == ELF_MAGIC) {
        for (int i = 0; i < n; i++) elf_raw_buf[i] = mem[i];
        uint64_t phdr_addr = 0;
        uint16_t phent = 0, phnum = 0;
        if (load_elf64_into_slot(elf_raw_buf, n, mem, &entry_addr, &phdr_addr, &phent, &phnum) != 0) {
            return -4;
        }
        if (vm_map_user(mem, PX_MAX, 1) != 0 || vm_map_user(mem + PX_MAX, USER_STACK, 0) != 0) {
            return -5;
        }
        user_rsp = setup_user_args_elf(mem, path, args, phdr_addr, phent, phnum, entry_addr);
    } else {
        if (n < (int)sizeof(PlxHeader)) return -3;
        PlxHeader* h = (PlxHeader*)mem;
        if (h->magic != PLX_MAGIC || h->entry >= (uint32_t)n || h->mem_size > PX_MAX) return -4;

        uint32_t total = h->mem_size > (uint32_t)n ? h->mem_size : (uint32_t)n;
        for (uint32_t i = (uint32_t)n; i < total; i++) mem[i] = 0;
        for (uint32_t i = PX_MAX; i < TASK_SLOT_SIZE; i++) mem[i] = 0;

        if (vm_map_user(mem, PX_MAX, 1) != 0 || vm_map_user(mem + PX_MAX, USER_STACK, 0) != 0) {
            return -5;
        }
        entry_addr = (uint64_t)(mem + h->entry);
        user_rsp = setup_user_args_plx(mem, path, args);
    }

    int tid = sched_spawn_user(name, entry_addr, user_rsp, (uint64_t)mem, TASK_SLOT_SIZE);
    if (tid < 0) return -6;
    (void)slot;
    return tid;
}

int px_run_mode(const char* name, int x, int y, int background) {
    if (name[0] == '\0') return px_err("Usage: ./<program>", x, y);

    int slot = alloc_user_slot();
    if (slot < 0) return px_err("./: no free process slots", x, y);
    uint8_t* mem = user_slots[slot];

    char path[300];
    int j = 0;
    if (name[0] != '/') path[j++] = '/';
    for (int k = 0; name[k] != '\0' && j < 298; k++) path[j++] = name[k];
    path[j] = '\0';

    int n = ext4_read_file_to_buffer(path, mem, PX_MAX);
    if (n < 0) { free_user_slot(slot); return px_err("./: no such file", x, y); }

    if (!background) sys_out_begin(x, y);

    int tid = spawn_loaded(name, path, 0, slot, mem, n);
    if (tid < 0) {
        free_user_slot(slot);
        return px_err("./: failed to load executable (PLX0 or ELF64 PIE)", x, y);
    }

    if (background) {
        printf("Started in background", x, y, 0, 255, 100, 255);
        return 1;
    }

    uint64_t code = sched_wait(tid);
    free_user_slot(slot);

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

int px_spawn_args(const char* name, const char* args) {
    if (!name || name[0] == '\0') return -1;

    int slot = alloc_user_slot();
    if (slot < 0) return -2;
    uint8_t* mem = user_slots[slot];

    char path[300];
    int j = 0;
    if (name[0] != '/') path[j++] = '/';
    for (int k = 0; name[k] != '\0' && j < 298; k++) path[j++] = name[k];
    path[j] = '\0';

    int n = ext4_read_file_to_buffer(path, mem, PX_MAX);
    if (n < 0) { free_user_slot(slot); return -3; }

    int tid = spawn_loaded(name, path, args, slot, mem, n);
    if (tid < 0) { free_user_slot(slot); return tid; }

    if (tid < MAX_TASKS) tid_to_slot_plus1[tid] = slot + 1;
    return tid;
}

int px_spawn(const char* name) {
    return px_spawn_args(name, 0);
}

uint64_t px_wait(int tid) {
    uint64_t code = sched_wait(tid);
    if (tid >= 0 && tid < MAX_TASKS && tid_to_slot_plus1[tid] > 0) {
        free_user_slot(tid_to_slot_plus1[tid] - 1);
        tid_to_slot_plus1[tid] = 0;
    }
    return code;
}
