#include "../../kernel/kernel/kernel.h"
#include "amdgpu.h"
#include "amdgpu_dce.h"

static amdgpu_device_t g_amdgpu_dev;

amdgpu_device_t *amdgpu_get_device(void) {
    return &g_amdgpu_dev;
}

int amdgpu_is_ready(void) {
    return (g_amdgpu_dev.present && g_amdgpu_dev.initialized) ? 1 : 0;
}

/*
 * Точка входа Этапа 0 (KMD: железо и память):
 *  1) Поиск AMD GPU (0x1002) на PCIe и маппинг BAR0 (VRAM), BAR2 (Doorbell), BAR5 (MMIO).
 *  2) Загрузка бинарников микрокода (CP, SMC, RLC, SDMA) из ext4 (/lib/firmware/amdgpu/).
 *  3) Инициализация аллокатора VRAM, таблицы GART и таблиц страниц GPUVM.
 */
int init_amdgpu(void) {
    amdgpu_log_str("\r\n[AMDGPU] === Stage 0: KMD Hardware & Memory Init ===\r\n");

    /* 1. PCIe & BARs */
    if (amdgpu_pci_probe(&g_amdgpu_dev) != 0) {
        return -1;
    }

    if (amdgpu_pci_map_bars(&g_amdgpu_dev) != 0) {
        amdgpu_log_str("[AMDGPU] Stage 0 aborted: BAR mapping failed.\r\n");
        return -2;
    }

    /* 2. Memory & GPUVM */
    if (amdgpu_vram_init(&g_amdgpu_dev) != 0) {
        amdgpu_log_str("[AMDGPU] WARNING: VRAM allocator init failed.\r\n");
    }

    if (amdgpu_gart_init(&g_amdgpu_dev, AMDGPU_GART_DEFAULT_SIZE) != 0) {
        amdgpu_log_str("[AMDGPU] WARNING: GART init failed.\r\n");
    }

    if (amdgpu_vm_init(&g_amdgpu_dev, &g_amdgpu_dev.kernel_vm, 0x0000000100000000ULL, 256ULL * 1024ULL * 1024ULL) != 0) {
        amdgpu_log_str("[AMDGPU] WARNING: Kernel GPUVM init failed.\r\n");
    }

    /* 3. Firmware (CP, SMC, RLC, SDMA) — требует смонтированной ext4 */
    if (amdgpu_ucode_load_all(&g_amdgpu_dev) != 0) {
        amdgpu_log_str("[AMDGPU] Firmware not fully loaded yet (place linux-firmware/amdgpu/*.bin on ext4).\r\n");
    } else if (g_amdgpu_dev.gart.ready) {
        /* Привязываем загруженные буферы микрокода в GART для последующего DMA на Этапе 1 */
        uint64_t gart_off = 0;
        for (int i = 0; i < AMDGPU_UCODE_ID_MAX; i++) {
            amdgpu_ucode_blob_t *b = &g_amdgpu_dev.ucode.blobs[i];
            if (!b->loaded || b->phys_addr == 0) continue;
            uint64_t map_sz = (b->file_size + AMDGPU_PAGE_SIZE - 1ULL) & ~(AMDGPU_PAGE_SIZE - 1ULL);
            if (amdgpu_gart_bind(&g_amdgpu_dev, gart_off, b->phys_addr, map_sz, AMDGPU_PTE_READABLE) == 0) {
                gart_off += map_sz;
            }
        }
        amdgpu_log_str("[AMDGPU] Bound loaded firmware buffers into GART (bytes=");
        amdgpu_log_dec(gart_off);
        amdgpu_log_str(")\r\n");
    }

    g_amdgpu_dev.initialized = (g_amdgpu_dev.mmio != NULL && g_amdgpu_dev.gart.ready && g_amdgpu_dev.kernel_vm.ready) ? 1 : 0;

    /* 4. Этап 1a: строго read-only диагностика DCE 11.2 / GMC 8.1 */
    if (g_amdgpu_dev.initialized && g_amdgpu_dev.family == AMDGPU_FAMILY_VI) {
        amdgpu_dce_probe_readonly(&g_amdgpu_dev);
        amdgpu_dce_i2c_probe_edid(&g_amdgpu_dev);
        amdgpu_dce_test_gop_display(&g_amdgpu_dev);
    }

    amdgpu_log_str("[AMDGPU] === Stage 0 finished (ready=");
    amdgpu_log_dec((uint64_t)g_amdgpu_dev.initialized);
    amdgpu_log_str(") ===\r\n\r\n");
    return g_amdgpu_dev.initialized ? 0 : -3;
}
