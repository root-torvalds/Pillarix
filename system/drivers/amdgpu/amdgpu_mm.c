#include "../../kernel/kernel/kernel.h"
#include "amdgpu.h"

extern uint64_t kernel_virtual_to_physical(void *virtual_addr);

/* Вспомогательное выделение 4KB-выровненной DMA-страницы */
static void *alloc_page_4k_zeroed(uint64_t bytes, uint64_t *out_phys) {
    void *raw = malloc((unsigned long)(bytes + AMDGPU_PAGE_SIZE));
    if (!raw) {
        if (out_phys) *out_phys = 0;
        return NULL;
    }
    uint64_t aligned = ((uint64_t)(uintptr_t)raw + (AMDGPU_PAGE_SIZE - 1ULL)) & ~(AMDGPU_PAGE_SIZE - 1ULL);
    memset((void *)(uintptr_t)aligned, 0, (unsigned long)bytes);
    if (out_phys) {
        uint64_t pa = kernel_virtual_to_physical((void *)(uintptr_t)aligned);
        *out_phys = pa ? pa : aligned;
    }
    return (void *)(uintptr_t)aligned;
}

/* =========================================================================
 * 1. VRAM Bitmap Allocator (гранулярность 64 КБ, выравнивание до 2 МБ+)
 * ========================================================================= */

static inline int vram_bit_get(const amdgpu_vram_alloc_t *va, uint32_t idx) {
    return (va->bitmap[idx >> 3] >> (idx & 7U)) & 1;
}

static inline void vram_bit_set(amdgpu_vram_alloc_t *va, uint32_t idx) {
    va->bitmap[idx >> 3] |= (uint8_t)(1U << (idx & 7U));
}

static inline void vram_bit_clr(amdgpu_vram_alloc_t *va, uint32_t idx) {
    va->bitmap[idx >> 3] &= (uint8_t)~(1U << (idx & 7U));
}

int amdgpu_vram_init(amdgpu_device_t *adev) {
    if (!adev) return -1;
    amdgpu_vram_alloc_t *va = &adev->vram;
    memset(va, 0, sizeof(*va));

    uint64_t raw_size = adev->vram_aper_size ? adev->vram_aper_size : adev->vram_real_size;
    if (raw_size < AMDGPU_VRAM_BLOCK_SIZE) {
        amdgpu_log_str("[AMDGPU] VRAM: invalid aperture size, allocator disabled.\r\n");
        return -1;
    }

    uint64_t max_managed = (uint64_t)AMDGPU_VRAM_MAX_BLOCKS * AMDGPU_VRAM_BLOCK_SIZE;
    va->base_phys    = adev->vram_phys;
    va->total_size   = adev->vram_real_size ? adev->vram_real_size : raw_size;
    va->managed_size = (raw_size > max_managed) ? max_managed : raw_size;
    va->total_blocks = (uint32_t)(va->managed_size / AMDGPU_VRAM_BLOCK_SIZE);
    va->used_blocks  = 0;
    va->next_hint    = 0;

    /* Резервируем первый 1 МБ (VGA/GOP BIOS/legacy fb) чтобы случайно не перезаписать */
    uint32_t reserve_blocks = (uint32_t)((1ULL * 1024ULL * 1024ULL) / AMDGPU_VRAM_BLOCK_SIZE);
    if (reserve_blocks < va->total_blocks) {
        for (uint32_t i = 0; i < reserve_blocks; i++) {
            vram_bit_set(va, i);
            va->used_blocks++;
        }
        va->next_hint = reserve_blocks;
    }

    amdgpu_log_str("[AMDGPU] VRAM allocator ready: ");
    amdgpu_log_dec(va->managed_size / (1024ULL * 1024ULL));
    amdgpu_log_str(" MB managed (");
    amdgpu_log_dec(va->total_blocks);
    amdgpu_log_str(" x 64KB blocks, reserved ");
    amdgpu_log_dec(reserve_blocks);
    amdgpu_log_str(")\r\n");
    return 0;
}

int amdgpu_vram_alloc(amdgpu_device_t *adev, uint64_t size, uint64_t align, amdgpu_bo_t *out_bo) {
    if (!adev || !out_bo || size == 0) return -1;
    memset(out_bo, 0, sizeof(*out_bo));

    amdgpu_vram_alloc_t *va = &adev->vram;
    if (va->total_blocks == 0) return -1;

    if (align < AMDGPU_VRAM_BLOCK_SIZE) {
        align = AMDGPU_VRAM_BLOCK_SIZE;
    }
    uint32_t align_blocks = (uint32_t)((align + AMDGPU_VRAM_BLOCK_SIZE - 1ULL) / AMDGPU_VRAM_BLOCK_SIZE);
    uint32_t need_blocks  = (uint32_t)((size + AMDGPU_VRAM_BLOCK_SIZE - 1ULL) / AMDGPU_VRAM_BLOCK_SIZE);
    if (need_blocks == 0 || need_blocks > va->total_blocks) return -1;

    /* Два прохода next-fit: от next_hint до конца, затем от 0 до next_hint */
    for (int pass = 0; pass < 2; pass++) {
        uint32_t start = (pass == 0) ? va->next_hint : 0;
        uint32_t limit = (pass == 0) ? va->total_blocks : va->next_hint;

        /* Выравниваем стартовый индекс */
        uint32_t rem = start % align_blocks;
        if (rem != 0) start += (align_blocks - rem);

        for (uint32_t i = start; i + need_blocks <= limit; i += align_blocks) {
            int free_run = 1;
            for (uint32_t j = 0; j < need_blocks; j++) {
                if (vram_bit_get(va, i + j)) {
                    free_run = 0;
                    break;
                }
            }
            if (free_run) {
                for (uint32_t j = 0; j < need_blocks; j++) {
                    vram_bit_set(va, i + j);
                }
                va->used_blocks += need_blocks;
                va->next_hint = (i + need_blocks) % va->total_blocks;

                uint64_t off = (uint64_t)i * AMDGPU_VRAM_BLOCK_SIZE;
                uint64_t sz  = (uint64_t)need_blocks * AMDGPU_VRAM_BLOCK_SIZE;
                out_bo->offset   = off;
                out_bo->size     = sz;
                out_bo->gpu_addr = adev->vram_mc_base + off;
                out_bo->cpu_addr = (adev->bars[AMDGPU_BAR_VRAM].mapped)
                    ? (void *)(uintptr_t)(va->base_phys + off)
                    : NULL;
                out_bo->domain   = AMDGPU_GEM_DOMAIN_VRAM;
                out_bo->valid    = 1;
                return 0;
            }
        }
    }

    return -1;
}

void amdgpu_vram_free(amdgpu_device_t *adev, amdgpu_bo_t *bo) {
    if (!adev || !bo || !bo->valid || bo->domain != AMDGPU_GEM_DOMAIN_VRAM) return;
    amdgpu_vram_alloc_t *va = &adev->vram;
    uint32_t start = (uint32_t)(bo->offset / AMDGPU_VRAM_BLOCK_SIZE);
    uint32_t count = (uint32_t)(bo->size / AMDGPU_VRAM_BLOCK_SIZE);

    for (uint32_t i = 0; i < count && (start + i) < va->total_blocks; i++) {
        if (vram_bit_get(va, start + i)) {
            vram_bit_clr(va, start + i);
            if (va->used_blocks > 0) va->used_blocks--;
        }
    }
    if (start < va->next_hint) {
        va->next_hint = start;
    }
    memset(bo, 0, sizeof(*bo));
}

void amdgpu_vram_get_stats(const amdgpu_device_t *adev, uint64_t *total_bytes, uint64_t *used_bytes, uint64_t *free_bytes) {
    if (!adev) return;
    uint64_t tot = (uint64_t)adev->vram.total_blocks * AMDGPU_VRAM_BLOCK_SIZE;
    uint64_t usr = (uint64_t)adev->vram.used_blocks * AMDGPU_VRAM_BLOCK_SIZE;
    if (total_bytes) *total_bytes = tot;
    if (used_bytes)  *used_bytes  = usr;
    if (free_bytes)  *free_bytes  = (tot >= usr) ? (tot - usr) : 0;
}

/* =========================================================================
 * 2. GART (Graphics Address Remapping Table) — таблица 4КБ PTE для DMA
 * ========================================================================= */

int amdgpu_gart_init(amdgpu_device_t *adev, uint64_t gart_size) {
    if (!adev) return -1;
    amdgpu_gart_t *gart = &adev->gart;
    memset(gart, 0, sizeof(*gart));

    if (gart_size == 0) gart_size = AMDGPU_GART_DEFAULT_SIZE;
    gart_size = (gart_size + AMDGPU_PAGE_SIZE - 1ULL) & ~(AMDGPU_PAGE_SIZE - 1ULL);

    uint32_t num_pages = (uint32_t)(gart_size / AMDGPU_PAGE_SIZE);
    uint64_t pte_bytes = (uint64_t)num_pages * sizeof(uint64_t);

    uint64_t phys = 0;
    uint64_t *table = (uint64_t *)alloc_page_4k_zeroed(pte_bytes, &phys);
    if (!table) {
        amdgpu_log_str("[AMDGPU] GART: failed to allocate PTE table.\r\n");
        return -1;
    }

    gart->table_size    = gart_size;
    gart->num_gpu_pages = num_pages;
    gart->cpu_table     = table;
    gart->phys_table    = phys;
    gart->gpu_mc_base   = 0x000000FF00000000ULL; /* Стандартное GART-окно (отдельно от VRAM) */

    /* Также резервируем место под копию таблицы в VRAM (если VRAM-аллокатор активен) */
    if (adev->vram.total_blocks > 0) {
        amdgpu_vram_alloc(adev, pte_bytes, AMDGPU_VRAM_BLOCK_SIZE, &gart->table_bo);
    }

    gart->ready = 1;

    amdgpu_log_str("[AMDGPU] GART initialized: window=");
    amdgpu_log_dec(gart_size / (1024ULL * 1024ULL));
    amdgpu_log_str(" MB, PTEs=");
    amdgpu_log_dec(num_pages);
    amdgpu_log_str(", table_pa=");
    amdgpu_log_hex(gart->phys_table);
    amdgpu_log_str("\r\n");
    return 0;
}

int amdgpu_gart_bind(amdgpu_device_t *adev, uint64_t gart_offset, uint64_t sys_phys, uint64_t size, uint64_t flags) {
    if (!adev || !adev->gart.ready) return -1;
    amdgpu_gart_t *gart = &adev->gart;

    if ((gart_offset & (AMDGPU_PAGE_SIZE - 1ULL)) || (sys_phys & (AMDGPU_PAGE_SIZE - 1ULL))) {
        return -1;
    }
    uint64_t end_off = gart_offset + ((size + AMDGPU_PAGE_SIZE - 1ULL) & ~(AMDGPU_PAGE_SIZE - 1ULL));
    if (end_off > gart->table_size || end_off < gart_offset) return -1;

    uint64_t pte_flags = flags | AMDGPU_PTE_VALID | AMDGPU_PTE_SYSTEM | AMDGPU_PTE_SNOOPED |
                         AMDGPU_PTE_READABLE | AMDGPU_PTE_WRITEABLE;

    for (uint64_t off = gart_offset, pa = sys_phys; off < end_off; off += AMDGPU_PAGE_SIZE, pa += AMDGPU_PAGE_SIZE) {
        uint32_t idx = (uint32_t)(off >> AMDGPU_PAGE_SHIFT);
        gart->cpu_table[idx] = (pa & AMDGPU_PTE_ADDR_MASK) | pte_flags;
    }
    __asm__ volatile("sfence" ::: "memory");
    return 0;
}

int amdgpu_gart_unbind(amdgpu_device_t *adev, uint64_t gart_offset, uint64_t size) {
    if (!adev || !adev->gart.ready) return -1;
    amdgpu_gart_t *gart = &adev->gart;

    uint64_t start = gart_offset & ~(AMDGPU_PAGE_SIZE - 1ULL);
    uint64_t end_off = gart_offset + ((size + AMDGPU_PAGE_SIZE - 1ULL) & ~(AMDGPU_PAGE_SIZE - 1ULL));
    if (end_off > gart->table_size || end_off < start) return -1;

    for (uint64_t off = start; off < end_off; off += AMDGPU_PAGE_SIZE) {
        uint32_t idx = (uint32_t)(off >> AMDGPU_PAGE_SHIFT);
        gart->cpu_table[idx] = 0;
    }
    __asm__ volatile("sfence" ::: "memory");
    return 0;
}

/* =========================================================================
 * 3. GPUVM — двухуровневая таблица страниц (PDB -> PTB -> 4KB PTE)
 * ========================================================================= */

int amdgpu_vm_init(amdgpu_device_t *adev, amdgpu_vm_t *vm, uint64_t va_base, uint64_t va_size) {
    (void)adev;
    if (!vm) return -1;
    memset(vm, 0, sizeof(*vm));

    uint64_t max_va_size = (uint64_t)AMDGPU_VM_MAX_PTBS * AMDGPU_VM_PTB_ENTRIES * AMDGPU_PAGE_SIZE;
    if (va_size == 0 || va_size > max_va_size) {
        va_size = max_va_size;
    }

    uint64_t pdb_phys = 0;
    uint64_t *pdb = (uint64_t *)alloc_page_4k_zeroed(AMDGPU_PAGE_SIZE, &pdb_phys);
    if (!pdb) {
        amdgpu_log_str("[AMDGPU] GPUVM: failed to allocate PDB.\r\n");
        return -1;
    }

    vm->pdb_cpu  = pdb;
    vm->pdb_phys = pdb_phys;
    vm->va_base  = va_base & ~(AMDGPU_PAGE_SIZE - 1ULL);
    vm->va_size  = va_size;
    vm->ready    = 1;

    amdgpu_log_str("[AMDGPU] GPUVM initialized: va_base=");
    amdgpu_log_hex(vm->va_base);
    amdgpu_log_str(", va_size=");
    amdgpu_log_dec(vm->va_size / (1024ULL * 1024ULL));
    amdgpu_log_str(" MB, pdb_pa=");
    amdgpu_log_hex(vm->pdb_phys);
    amdgpu_log_str("\r\n");
    return 0;
}

int amdgpu_vm_map_page(amdgpu_vm_t *vm, uint64_t gpu_va, uint64_t phys_addr, uint64_t flags) {
    if (!vm || !vm->ready) return -1;
    if (gpu_va < vm->va_base || gpu_va >= vm->va_base + vm->va_size) return -1;

    uint64_t rel = gpu_va - vm->va_base;
    uint64_t page_idx = rel >> AMDGPU_PAGE_SHIFT;
    uint32_t pde_idx  = (uint32_t)(page_idx / AMDGPU_VM_PTB_ENTRIES);
    uint32_t pte_idx  = (uint32_t)(page_idx % AMDGPU_VM_PTB_ENTRIES);

    if (pde_idx >= AMDGPU_VM_MAX_PTBS) return -1;

    if (!vm->ptb_cpu[pde_idx]) {
        uint64_t ptb_phys = 0;
        uint64_t *ptb = (uint64_t *)alloc_page_4k_zeroed(AMDGPU_PAGE_SIZE, &ptb_phys);
        if (!ptb) return -1;

        vm->ptb_cpu[pde_idx]  = ptb;
        vm->ptb_phys[pde_idx] = ptb_phys;
        vm->pdb_cpu[pde_idx]  = (ptb_phys & AMDGPU_PTE_ADDR_MASK) | AMDGPU_PDE_VALID;
    }

    uint64_t old_pte = vm->ptb_cpu[pde_idx][pte_idx];
    vm->ptb_cpu[pde_idx][pte_idx] = (phys_addr & AMDGPU_PTE_ADDR_MASK) | flags | AMDGPU_PTE_VALID;
    if (!(old_pte & AMDGPU_PTE_VALID)) {
        vm->mapped_pages++;
    }
    return 0;
}

int amdgpu_vm_map_range(amdgpu_vm_t *vm, uint64_t gpu_va, uint64_t phys_addr, uint64_t size, uint64_t flags) {
    if (!vm || !vm->ready || size == 0) return -1;
    uint64_t aligned_va   = gpu_va & ~(AMDGPU_PAGE_SIZE - 1ULL);
    uint64_t aligned_pa   = phys_addr & ~(AMDGPU_PAGE_SIZE - 1ULL);
    uint64_t aligned_size = (size + AMDGPU_PAGE_SIZE - 1ULL) & ~(AMDGPU_PAGE_SIZE - 1ULL);

    for (uint64_t off = 0; off < aligned_size; off += AMDGPU_PAGE_SIZE) {
        if (amdgpu_vm_map_page(vm, aligned_va + off, aligned_pa + off, flags) != 0) {
            return -1;
        }
    }
    __asm__ volatile("sfence" ::: "memory");
    return 0;
}

int amdgpu_vm_unmap_range(amdgpu_vm_t *vm, uint64_t gpu_va, uint64_t size) {
    if (!vm || !vm->ready || size == 0) return -1;
    uint64_t aligned_va   = gpu_va & ~(AMDGPU_PAGE_SIZE - 1ULL);
    uint64_t aligned_size = (size + AMDGPU_PAGE_SIZE - 1ULL) & ~(AMDGPU_PAGE_SIZE - 1ULL);

    for (uint64_t off = 0; off < aligned_size; off += AMDGPU_PAGE_SIZE) {
        uint64_t cur = aligned_va + off;
        if (cur < vm->va_base || cur >= vm->va_base + vm->va_size) continue;
        uint64_t page_idx = (cur - vm->va_base) >> AMDGPU_PAGE_SHIFT;
        uint32_t pde_idx  = (uint32_t)(page_idx / AMDGPU_VM_PTB_ENTRIES);
        uint32_t pte_idx  = (uint32_t)(page_idx % AMDGPU_VM_PTB_ENTRIES);
        if (pde_idx >= AMDGPU_VM_MAX_PTBS || !vm->ptb_cpu[pde_idx]) continue;

        if (vm->ptb_cpu[pde_idx][pte_idx] & AMDGPU_PTE_VALID) {
            vm->ptb_cpu[pde_idx][pte_idx] = 0;
            if (vm->mapped_pages > 0) vm->mapped_pages--;
        }
    }
    __asm__ volatile("sfence" ::: "memory");
    return 0;
}

uint64_t amdgpu_vm_translate(const amdgpu_vm_t *vm, uint64_t gpu_va) {
    if (!vm || !vm->ready) return 0;
    if (gpu_va < vm->va_base || gpu_va >= vm->va_base + vm->va_size) return 0;

    uint64_t page_idx = (gpu_va - vm->va_base) >> AMDGPU_PAGE_SHIFT;
    uint32_t pde_idx  = (uint32_t)(page_idx / AMDGPU_VM_PTB_ENTRIES);
    uint32_t pte_idx  = (uint32_t)(page_idx % AMDGPU_VM_PTB_ENTRIES);
    if (pde_idx >= AMDGPU_VM_MAX_PTBS || !vm->ptb_cpu[pde_idx]) return 0;

    uint64_t pte = vm->ptb_cpu[pde_idx][pte_idx];
    if (!(pte & AMDGPU_PTE_VALID)) return 0;

    return (pte & AMDGPU_PTE_ADDR_MASK) | (gpu_va & (AMDGPU_PAGE_SIZE - 1ULL));
}

void amdgpu_vm_destroy(amdgpu_vm_t *vm) {
    if (!vm) return;
    /* Память alloc_page_4k_zeroed не хранит исходный unaligned ptr — для этапа 0 просто сбрасываем структуру */
    memset(vm, 0, sizeof(*vm));
}
