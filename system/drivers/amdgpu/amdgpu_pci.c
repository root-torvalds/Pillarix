#include "../../kernel/kernel/kernel.h"
#include "amdgpu.h"

/* Внешние функции PCI и трансляции адресов из ядра Pillarix */
extern uint32_t pci_read_config_dword(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset);
extern void     pci_write_config_dword(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint32_t val);
extern uint16_t pci_read_config_word(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset);
extern uint8_t  pci_read_config_byte(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset);

/* Таблица наиболее распространённых AMD GPU (GCN / Vega / RDNA) */
static const amdgpu_chip_info_t g_amdgpu_chip_table[] = {
    /* Southern Islands (GCN 1.0) */
    { 0x6798, AMDGPU_FAMILY_SI,  "Tahiti XT (HD 7970)",         "tahiti"     },
    { 0x679A, AMDGPU_FAMILY_SI,  "Tahiti PRO (HD 7950)",        "tahiti"     },
    { 0x6818, AMDGPU_FAMILY_SI,  "Pitcairn XT (HD 7870)",       "pitcairn"   },
    { 0x6819, AMDGPU_FAMILY_SI,  "Pitcairn PRO (HD 7850)",      "pitcairn"   },
    { 0x683D, AMDGPU_FAMILY_SI,  "Cape Verde XT (HD 7770)",     "verde"      },

    /* Sea Islands (GCN 2.0) */
    { 0x6658, AMDGPU_FAMILY_CIK, "Bonaire XT (R7 260X)",        "bonaire"    },
    { 0x67B0, AMDGPU_FAMILY_CIK, "Hawaii XT (R9 290X/390X)",    "hawaii"     },
    { 0x67B1, AMDGPU_FAMILY_CIK, "Hawaii PRO (R9 290/390)",     "hawaii"     },

    /* Volcanic Islands / Polaris (GCN 3.0/4.0) */
    { 0x6939, AMDGPU_FAMILY_VI,  "Tonga PRO (R9 285/380)",      "tonga"      },
    { 0x7300, AMDGPU_FAMILY_VI,  "Fiji (R9 Fury/Nano)",         "fiji"       },
    { 0x67DF, AMDGPU_FAMILY_VI,  "Polaris 10 (RX 470/480/570/580)", "polaris10" },
    { 0x67EF, AMDGPU_FAMILY_VI,  "Polaris 11 (RX 460/560)",     "polaris11"  },
    { 0x699F, AMDGPU_FAMILY_VI,  "Polaris 12 (RX 550)",         "polaris12"  },
    { 0x6FDF, AMDGPU_FAMILY_VI,  "Polaris 20 (RX 580 2048SP)",  "polaris10"  },

    /* Vega (GCN 5.0 / AI) */
    { 0x687F, AMDGPU_FAMILY_AI,  "Vega 10 (RX Vega 56/64)",     "vega10"     },
    { 0x66AF, AMDGPU_FAMILY_AI,  "Vega 20 (Radeon VII)",        "vega20"     },
    { 0x15DD, AMDGPU_FAMILY_AI,  "Raven Ridge (Vega APU)",      "raven"      },
    { 0x15D8, AMDGPU_FAMILY_AI,  "Picasso (Vega APU)",          "picasso"    },
    { 0x1636, AMDGPU_FAMILY_AI,  "Renoir (Vega APU)",           "renoir"     },

    /* RDNA 1 (Navi 1x) */
    { 0x731F, AMDGPU_FAMILY_NV,  "Navi 10 (RX 5600/5700)",      "navi10"     },
    { 0x7340, AMDGPU_FAMILY_NV,  "Navi 14 (RX 5500)",           "navi14"     },
    { 0x7360, AMDGPU_FAMILY_NV,  "Navi 12 (RX 5600M)",          "navi12"     },

    /* RDNA 2 (Navi 2x) */
    { 0x73BF, AMDGPU_FAMILY_NV,  "Navi 21 (RX 6800/6900)",      "sienna_cichlid" },
    { 0x73DF, AMDGPU_FAMILY_NV,  "Navi 22 (RX 6700)",           "navy_flounder"  },
    { 0x73FF, AMDGPU_FAMILY_NV,  "Navi 23 (RX 6600)",           "dimgrey_cavefish" },
    { 0x743F, AMDGPU_FAMILY_NV,  "Navi 24 (RX 6400/6500)",      "beige_goby"     },

    /* RDNA 3 (Navi 3x) */
    { 0x744C, AMDGPU_FAMILY_NV,  "Navi 31 (RX 7900)",           "gc_11_0_0"  },
    { 0x747E, AMDGPU_FAMILY_NV,  "Navi 32 (RX 7700/7800)",      "gc_11_0_2"  },
    { 0x7480, AMDGPU_FAMILY_NV,  "Navi 33 (RX 7600)",           "gc_11_0_1"  },

    { 0x0000, AMDGPU_FAMILY_UNKNOWN, "Unknown AMD GPU",         "unknown"    }
};

/* ---- Логирование в последовательный порт COM1 (0x3F8) ---- */
static inline void amdgpu_ser_ch(char c) {
    outb(0x3F8, (uint8_t)c);
}

void amdgpu_log_str(const char *s) {
    if (!s) return;
    while (*s) {
        amdgpu_ser_ch(*s++);
    }
}

void amdgpu_log_hex(uint64_t val) {
    static const char hex[] = "0123456789ABCDEF";
    amdgpu_log_str("0x");
    int started = 0;
    for (int i = 60; i >= 0; i -= 4) {
        uint8_t n = (uint8_t)((val >> i) & 0xFU);
        if (n != 0 || started || i == 0) {
            amdgpu_ser_ch(hex[n]);
            started = 1;
        }
    }
}

void amdgpu_log_dec(uint64_t val) {
    char buf[24];
    int idx = 0;
    if (val == 0) {
        amdgpu_ser_ch('0');
        return;
    }
    while (val > 0 && idx < 23) {
        buf[idx++] = (char)('0' + (val % 10ULL));
        val /= 10ULL;
    }
    while (idx > 0) {
        amdgpu_ser_ch(buf[--idx]);
    }
}

void amdgpu_log_kv_hex(const char *key, uint64_t val) {
    amdgpu_log_str("[AMDGPU] ");
    amdgpu_log_str(key);
    amdgpu_log_str(" = ");
    amdgpu_log_hex(val);
    amdgpu_log_str("\r\n");
}

void amdgpu_log_kv_str(const char *key, const char *val) {
    amdgpu_log_str("[AMDGPU] ");
    amdgpu_log_str(key);
    amdgpu_log_str(" = ");
    amdgpu_log_str(val ? val : "(null)");
    amdgpu_log_str("\r\n");
}

const amdgpu_chip_info_t *amdgpu_lookup_chip(uint16_t device_id) {
    for (size_t i = 0; g_amdgpu_chip_table[i].device_id != 0; i++) {
        if (g_amdgpu_chip_table[i].device_id == device_id) {
            return &g_amdgpu_chip_table[i];
        }
    }
    return &g_amdgpu_chip_table[sizeof(g_amdgpu_chip_table) / sizeof(g_amdgpu_chip_table[0]) - 1];
}

/* ---- Чтение/запись одного BAR и вычисление его размера ---- */
static void probe_single_bar(uint8_t bus, uint8_t slot, uint8_t func, int bar_idx, amdgpu_bar_t *out) {
    memset(out, 0, sizeof(*out));
    uint8_t off = (uint8_t)(PCI_REG_BAR0 + bar_idx * 4);
    uint32_t orig_lo = pci_read_config_dword(bus, slot, func, off);

    if (orig_lo == 0 || orig_lo == 0xFFFFFFFFU) {
        return;
    }

    if (orig_lo & 1U) {
        /* I/O BAR */
        out->is_io = 1;
        out->phys_addr = (uint64_t)(orig_lo & ~0x3U);

        pci_write_config_dword(bus, slot, func, off, 0xFFFFFFFFU);
        uint32_t mask_lo = pci_read_config_dword(bus, slot, func, off);
        pci_write_config_dword(bus, slot, func, off, orig_lo);

        uint32_t sz_mask = mask_lo & ~0x3U;
        if (sz_mask != 0) {
            out->size = (uint64_t)((~sz_mask) + 1U);
        }
        return;
    }

    uint32_t type = (orig_lo >> 1) & 0x3U;
    out->is_prefetch = (orig_lo >> 3) & 0x1U;

    if (type == 0x2U && bar_idx < 5) {
        /* 64-битный MMIO BAR */
        out->is_64bit = 1;
        uint32_t orig_hi = pci_read_config_dword(bus, slot, func, (uint8_t)(off + 4));
        out->phys_addr = ((uint64_t)orig_hi << 32) | (uint64_t)(orig_lo & ~0xFU);

        /* Определение размера 64-битного BAR */
        pci_write_config_dword(bus, slot, func, off, 0xFFFFFFFFU);
        pci_write_config_dword(bus, slot, func, (uint8_t)(off + 4), 0xFFFFFFFFU);
        uint32_t mask_lo = pci_read_config_dword(bus, slot, func, off);
        uint32_t mask_hi = pci_read_config_dword(bus, slot, func, (uint8_t)(off + 4));
        pci_write_config_dword(bus, slot, func, off, orig_lo);
        pci_write_config_dword(bus, slot, func, (uint8_t)(off + 4), orig_hi);

        uint64_t mask = ((uint64_t)mask_hi << 32) | (uint64_t)(mask_lo & ~0xFU);
        if (mask != 0) {
            out->size = (~mask) + 1ULL;
        }
    } else {
        /* 32-битный MMIO BAR */
        out->phys_addr = (uint64_t)(orig_lo & ~0xFU);

        pci_write_config_dword(bus, slot, func, off, 0xFFFFFFFFU);
        uint32_t mask_lo = pci_read_config_dword(bus, slot, func, off);
        pci_write_config_dword(bus, slot, func, off, orig_lo);

        uint32_t sz_mask = mask_lo & ~0xFU;
        if (sz_mask != 0) {
            out->size = (uint64_t)((~sz_mask) + 1U);
        }
    }
}

/* ---- Поиск видеокарты AMD (0x1002) на шине PCIe ---- */
int amdgpu_pci_probe(amdgpu_device_t *adev) {
    if (!adev) return -1;
    memset(adev, 0, sizeof(*adev));

    amdgpu_log_str("[AMDGPU] Scanning PCIe bus for vendor 0x1002...\r\n");

    for (uint32_t bus = 0; bus < 256; bus++) {
        for (uint8_t slot = 0; slot < 32; slot++) {
            uint16_t vendor0 = pci_read_config_word((uint8_t)bus, slot, 0, PCI_REG_VENDOR_ID);
            if (vendor0 == 0xFFFFU) continue;

            uint8_t hdr = pci_read_config_byte((uint8_t)bus, slot, 0, PCI_REG_HEADER_TYPE);
            uint8_t max_func = (hdr & 0x80U) ? 8 : 1;

            for (uint8_t func = 0; func < max_func; func++) {
                uint16_t vendor = pci_read_config_word((uint8_t)bus, slot, func, PCI_REG_VENDOR_ID);
                if (vendor != PCI_VENDOR_ID_AMD) continue;

                uint32_t class_reg = pci_read_config_dword((uint8_t)bus, slot, func, PCI_REG_REVISION_ID);
                uint8_t base_class = (uint8_t)((class_reg >> 24) & 0xFFU);
                if (base_class != PCI_CLASS_DISPLAY) continue;

                adev->present          = 1;
                adev->bus              = (uint8_t)bus;
                adev->slot             = slot;
                adev->func             = func;
                adev->vendor_id        = vendor;
                adev->device_id        = pci_read_config_word((uint8_t)bus, slot, func, PCI_REG_DEVICE_ID);
                adev->subsys_vendor_id = pci_read_config_word((uint8_t)bus, slot, func, PCI_REG_SUBSYS_VENDOR_ID);
                adev->subsys_id        = pci_read_config_word((uint8_t)bus, slot, func, PCI_REG_SUBSYS_ID);
                adev->revision_id      = (uint8_t)(class_reg & 0xFFU);
                adev->irq_line         = pci_read_config_byte((uint8_t)bus, slot, func, PCI_REG_INTERRUPT_LINE);

                const amdgpu_chip_info_t *info = amdgpu_lookup_chip(adev->device_id);
                adev->family    = info->family;
                adev->chip_name = info->name;
                adev->fw_prefix = info->fw_prefix;

                amdgpu_log_str("[AMDGPU] Found AMD GPU at BDF ");
                amdgpu_log_dec(adev->bus);
                amdgpu_log_str(":");
                amdgpu_log_dec(adev->slot);
                amdgpu_log_str(".");
                amdgpu_log_dec(adev->func);
                amdgpu_log_str("\r\n");

                amdgpu_log_kv_hex("Device ID", adev->device_id);
                amdgpu_log_kv_hex("Revision", adev->revision_id);
                amdgpu_log_kv_str("Chip", adev->chip_name);
                amdgpu_log_kv_str("FW prefix", adev->fw_prefix);

                return 0;
            }
        }
    }

    amdgpu_log_str("[AMDGPU] No AMD GPU (0x1002) found on PCIe bus.\r\n");
    return -1;
}

/* ---- Маппинг BAR0 (VRAM), BAR2 (Doorbell), BAR5 (MMIO) ---- */
int amdgpu_pci_map_bars(amdgpu_device_t *adev) {
    if (!adev || !adev->present) return -1;

    /* Сначала временно отключаем Memory/IO декодирование на время замера размеров BAR */
    uint16_t cmd_orig = pci_read_config_word(adev->bus, adev->slot, adev->func, PCI_REG_COMMAND);
    uint16_t cmd_probe = (uint16_t)(cmd_orig & ~(PCI_CMD_MEM_SPACE | PCI_CMD_IO_SPACE));
    pci_write_config_dword(adev->bus, adev->slot, adev->func, PCI_REG_COMMAND, cmd_probe);

    for (int i = 0; i < 6; ) {
        probe_single_bar(adev->bus, adev->slot, adev->func, i, &adev->bars[i]);
        if (adev->bars[i].is_64bit) {
            /* Следующий слот занят старшей половиной 64-битного адреса */
            if (i + 1 < 6) {
                memset(&adev->bars[i + 1], 0, sizeof(adev->bars[i + 1]));
            }
            i += 2;
        } else {
            i += 1;
        }
    }

    /* Включаем Memory Space и Bus Mastering (нужен для DMA микрокода и GART) */
    uint16_t cmd_new = (uint16_t)(cmd_orig | PCI_CMD_MEM_SPACE | PCI_CMD_BUS_MASTER);
    pci_write_config_dword(adev->bus, adev->slot, adev->func, PCI_REG_COMMAND, cmd_new);

    /*
     * В ядре Pillarix (UEFI x86_64) физическое адресное пространство отображено 1:1 (identity map).
     * Для MMIO (BAR5) и Doorbell (BAR2) сохраняем прямой volatile-указатель на phys_addr.
     * Для BAR0 (VRAM) сохраняем базовый физический адрес и размер видимой апертуры.
     */
    amdgpu_bar_t *bar_vram = &adev->bars[AMDGPU_BAR_VRAM];
    amdgpu_bar_t *bar_db   = &adev->bars[AMDGPU_BAR_DOORBELL];
    amdgpu_bar_t *bar_mmio = &adev->bars[AMDGPU_BAR_MMIO];

    if (bar_vram->phys_addr != 0 && bar_vram->size != 0 && !bar_vram->is_io) {
        bar_vram->virt   = (volatile void *)(uintptr_t)bar_vram->phys_addr;
        bar_vram->mapped = 1;
        adev->vram_phys      = bar_vram->phys_addr;
        adev->vram_aper_size = bar_vram->size;
        adev->vram_real_size = bar_vram->size;
        adev->vram_mc_base   = 0x000000F400000000ULL; /* Стандартное окно GPU MC для современных dGPU */

        amdgpu_log_kv_hex("BAR0 (VRAM) phys", bar_vram->phys_addr);
        amdgpu_log_kv_hex("BAR0 (VRAM) size", bar_vram->size);
    } else {
        amdgpu_log_str("[AMDGPU] WARNING: BAR0 (VRAM) not present or invalid.\r\n");
    }

    if (bar_db->phys_addr != 0 && bar_db->size != 0 && !bar_db->is_io) {
        bar_db->virt   = (volatile void *)(uintptr_t)bar_db->phys_addr;
        bar_db->mapped = 1;
        adev->doorbell      = (volatile uint32_t *)(uintptr_t)bar_db->phys_addr;
        adev->doorbell_size = bar_db->size;

        amdgpu_log_kv_hex("BAR2 (Doorbell) phys", bar_db->phys_addr);
        amdgpu_log_kv_hex("BAR2 (Doorbell) size", bar_db->size);
    } else {
        amdgpu_log_str("[AMDGPU] WARNING: BAR2 (Doorbell) not present or invalid.\r\n");
    }

    if (bar_mmio->phys_addr != 0 && bar_mmio->size != 0 && !bar_mmio->is_io) {
        bar_mmio->virt   = (volatile void *)(uintptr_t)bar_mmio->phys_addr;
        bar_mmio->mapped = 1;
        adev->mmio      = (volatile uint32_t *)(uintptr_t)bar_mmio->phys_addr;
        adev->mmio_size = bar_mmio->size;

        amdgpu_log_kv_hex("BAR5 (MMIO) phys", bar_mmio->phys_addr);
        amdgpu_log_kv_hex("BAR5 (MMIO) size", bar_mmio->size);
    } else {
        amdgpu_log_str("[AMDGPU] ERROR: BAR5 (MMIO) not present or invalid!\r\n");
        return -1;
    }

    /* Пробное чтение реального объёма VRAM из регистров GPU (в мегабайтах) */
    uint32_t memsize_reg = (adev->family >= AMDGPU_FAMILY_AI)
        ? AMDGPU_MM_RCC_CONFIG_MEMSIZE
        : AMDGPU_MM_CONFIG_MEMSIZE;
    uint32_t mem_mb = amdgpu_rreg32(adev, memsize_reg);
    if (mem_mb != 0 && mem_mb != 0xFFFFFFFFU && mem_mb <= (128U * 1024U)) {
        adev->vram_real_size = (uint64_t)mem_mb * 1024ULL * 1024ULL;
        amdgpu_log_str("[AMDGPU] Detected VRAM size from MMIO: ");
        amdgpu_log_dec(mem_mb);
        amdgpu_log_str(" MB\r\n");
    } else {
        amdgpu_log_str("[AMDGPU] Using BAR0 aperture as VRAM size: ");
        amdgpu_log_dec(adev->vram_aper_size / (1024ULL * 1024ULL));
        amdgpu_log_str(" MB\r\n");
    }

    return 0;
}

/* ---- Доступ к регистрам MMIO (BAR5) ---- */
uint32_t amdgpu_rreg32(const amdgpu_device_t *adev, uint32_t reg_idx) {
    if (!adev || !adev->mmio) return 0xFFFFFFFFU;
    uint64_t byte_off = (uint64_t)reg_idx * 4ULL;
    if (byte_off + 4ULL <= adev->mmio_size) {
        return adev->mmio[reg_idx];
    }
    /* Если смещение выходит за размер BAR5 — используем косвенный доступ MM_INDEX/MM_DATA */
    return amdgpu_rreg32_pcie(adev, (uint32_t)byte_off);
}

void amdgpu_wreg32(const amdgpu_device_t *adev, uint32_t reg_idx, uint32_t val) {
    if (!adev || !adev->mmio) return;
    uint64_t byte_off = (uint64_t)reg_idx * 4ULL;
    if (byte_off + 4ULL <= adev->mmio_size) {
        adev->mmio[reg_idx] = val;
        return;
    }
    amdgpu_wreg32_pcie(adev, (uint32_t)byte_off, val);
}

uint32_t amdgpu_rreg32_pcie(const amdgpu_device_t *adev, uint32_t reg_addr) {
    if (!adev || !adev->mmio) return 0xFFFFFFFFU;
    adev->mmio[AMDGPU_MM_INDEX] = reg_addr;
    __asm__ volatile("mfence" ::: "memory");
    return adev->mmio[AMDGPU_MM_DATA];
}

void amdgpu_wreg32_pcie(const amdgpu_device_t *adev, uint32_t reg_addr, uint32_t val) {
    if (!adev || !adev->mmio) return;
    adev->mmio[AMDGPU_MM_INDEX] = reg_addr;
    __asm__ volatile("mfence" ::: "memory");
    adev->mmio[AMDGPU_MM_DATA] = val;
    __asm__ volatile("mfence" ::: "memory");
}

/* ---- Запись в Doorbell (BAR2) ---- */
void amdgpu_doorbell_write(const amdgpu_device_t *adev, uint32_t dw_offset, uint32_t val) {
    if (!adev || !adev->doorbell) return;
    uint64_t byte_off = (uint64_t)dw_offset * 4ULL;
    if (byte_off + 4ULL > adev->doorbell_size) return;
    adev->doorbell[dw_offset] = val;
    __asm__ volatile("sfence" ::: "memory");
}
