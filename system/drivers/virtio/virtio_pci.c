#include "../../kernel/kernel/kernel.h"

virtio_pci_device_t my_gpu;
static virtio_pci_device_t virtio_devs[MAX_VIRTIO_DEVS];
static int virtio_dev_count = 0;
static int virtio_gpu_dev_index = -1;
static volatile int virtio_gpu_scanout_ready = 0;
static spinlock_t virtio_q_lock = SPINLOCK_INIT;
static ticket_lock_t virtio_cmd_lock = TICKET_LOCK_INIT;
static wait_queue_t virtio_q_waitq[MAX_VIRTIO_QUEUES];
static volatile int virtio_q_waitq_ready = 0;
static volatile int virtio_gpu_irq_registered = 0;

static void virtio_waitq_init_once(void) {
    if (!__atomic_load_n(&virtio_q_waitq_ready, __ATOMIC_ACQUIRE)) {
        for (int i = 0; i < MAX_VIRTIO_QUEUES; i++) {
            wq_init(&virtio_q_waitq[i]);
        }
        __atomic_store_n(&virtio_q_waitq_ready, 1, __ATOMIC_RELEASE);
    }
}

static inline uint64_t virtio_read_rflags(void) {
    uint64_t flags;
    __asm__ volatile("pushfq; pop %0" : "=r"(flags) :: "memory");
    return flags;
}

#define MAX_DMA_REGIONS 128
typedef struct {
    int      used;
    int      tgid;
    uint64_t phys_addr;
    uint64_t len;
} VirtioDmaRegion;

static VirtioDmaRegion dma_regions[MAX_DMA_REGIONS];
static spinlock_t dma_lock = SPINLOCK_INIT;

extern void* memset(void* ptr, int value, unsigned long num);
extern void* malloc(unsigned long size);
extern EFI_GRAPHICS_OUTPUT_BLT_PIXEL* virtual_framebuffer;
extern uint32_t g_screen_w;
extern uint32_t g_screen_h;

static void vio_ser_ch(char c) {
    __asm__ volatile("outb %0, %1" : : "a"((uint8_t)c), "Nd"((uint16_t)0x3F8));
}
void vio_ser_puts(const char *str) {
    while (str && *str) vio_ser_ch(*str++);
}
void vio_ser_hex(uint64_t val) {
    static const char h[] = "0123456789ABCDEF";
    vio_ser_puts("0x");
    for (int i = 60; i >= 0; i -= 4) {
        vio_ser_ch(h[(val >> i) & 0xFU]);
    }
}

static inline void outdword(uint16_t port, uint32_t value) {
    __asm__ volatile("outl %0, %1" : : "a"(value), "Nd"(port));
}

static inline uint32_t indword(uint16_t port) {
    uint32_t ret;
    __asm__ volatile("inl %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

uint32_t pci_read_config_dword(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset) {
    uint32_t address = (uint32_t)(((uint32_t)bus << 16) | ((uint32_t)slot << 11) |
                       ((uint32_t)func << 8) | (offset & 0xFC) | 0x80000000U);
    outdword(0x0CF8, address);
    return indword(0x0CFC);
}

void pci_write_config_dword(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint32_t val) {
    uint32_t address = (uint32_t)(((uint32_t)bus << 16) | ((uint32_t)slot << 11) |
                       ((uint32_t)func << 8) | (offset & 0xFC) | 0x80000000U);
    outdword(0x0CF8, address);
    outdword(0x0CFC, val);
}

uint16_t pci_read_config_word(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset) {
    uint32_t val = pci_read_config_dword(bus, slot, func, offset);
    return (uint16_t)((val >> ((offset & 2) * 8)) & 0xFFFF);
}

uint8_t pci_read_config_byte(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset) {
    uint32_t val = pci_read_config_dword(bus, slot, func, offset);
    return (uint8_t)((val >> ((offset & 3) * 8)) & 0xFF);
}

uint64_t kernel_virtual_to_physical(void *virtual_addr) {
    if (!virtual_addr) return 0;
    return vm_virt_to_phys((uint64_t)(uintptr_t)virtual_addr);
}

virtio_pci_device_t *virtio_gpu_get_device(void) {
    if (virtio_gpu_dev_index >= 0 && virtio_gpu_dev_index < virtio_dev_count) {
        virtio_pci_device_t *vdev = &virtio_devs[virtio_gpu_dev_index];
        if (vdev->present && vdev->common_cfg) {
            return vdev;
        }
    }
    if (my_gpu.common_cfg) {
        return &my_gpu;
    }
    return 0;
}

static void virtio_gpu_setup_irq(virtio_pci_device_t *vdev) {
    if (!vdev || __atomic_load_n(&virtio_gpu_irq_registered, __ATOMIC_ACQUIRE)) return;
    virtio_waitq_init_once();

    /* clear INTx disable */
    uint32_t cmd_sts = pci_read_config_dword(vdev->bus, vdev->slot, vdev->func, 0x04);
    if (cmd_sts & (1U << 10)) {
        pci_write_config_dword(vdev->bus, vdev->slot, vdev->func, 0x04, (cmd_sts & 0xFFFFU) & ~(1U << 10));
    }

    uint8_t irq = pci_read_config_byte(vdev->bus, vdev->slot, vdev->func, 0x3C);
    if (irq > 0 && irq < 24) {
        io_apic_set_redirect(irq, VIRTIO_GPU_IRQ_VECTOR);
        __atomic_store_n(&virtio_gpu_irq_registered, 1, __ATOMIC_RELEASE);
    }
}

void virtio_gpu_irq_handler_c(void) {
    virtio_pci_device_t *vdev = virtio_gpu_get_device();
    if (vdev && vdev->isr_cfg) {
        /* reading ISR acks INTx */
        volatile uint8_t isr = *(vdev->isr_cfg);
        (void)isr;
    }
    if (__atomic_load_n(&virtio_q_waitq_ready, __ATOMIC_ACQUIRE)) {
        for (int i = 0; i < MAX_VIRTIO_QUEUES; i++) {
            wq_wake_all(&virtio_q_waitq[i]);
        }
    }
    send_apic_eoi();
}

int virtio_gpu_is_ready(void) {
    virtio_pci_device_t *vdev = virtio_gpu_get_device();
    if (!vdev || !vdev->common_cfg) return 0;
    if ((vdev->common_cfg->device_status & VIRTIO_STATUS_DRIVER_OK) == 0) return 0;
    if (!vdev->queues[0].desc || !vdev->queues[0].avail || !vdev->queues[0].used) return 0;
    return 1;
}

int virtio_gpu_hw_scanout_active(void) {
    return virtio_gpu_scanout_ready && virtio_gpu_is_ready();
}

void virtio_gpu_set_scanout_active(int active) {
    virtio_gpu_scanout_ready = active ? 1 : 0;
}

static void sync_gpu_mirror(const virtio_pci_device_t *vdev) {
    if (vdev && vdev != &my_gpu && vdev->device_type == VIRTIO_DEV_TYPE_GPU) {
        my_gpu = *vdev;
    }
}

static void* alloc_dma_4k(uint32_t size, void** out_raw) {
    uint8_t* raw = (uint8_t*)malloc((unsigned long)size + 4096UL);
    if (!raw) {
        if (out_raw) *out_raw = 0;
        return 0;
    }
    if (out_raw) *out_raw = raw;
    uint64_t aligned = ((uint64_t)raw + 4095ULL) & ~4095ULL;
    memset((void*)aligned, 0, size);
    return (void*)aligned;
}

void* kernel_alloc_pages_aligned(uint32_t size, uint32_t alignment) {
    (void)alignment;
    return alloc_dma_4k(size, 0);
}

void virtio_dma_register(int tgid, uint64_t phys_addr, uint64_t len) {
    if (len == 0 || phys_addr == 0) return;
    uint64_t flags = spin_lock_irqsave(&dma_lock);
    for (int i = 0; i < MAX_DMA_REGIONS; i++) {
        if (!dma_regions[i].used) {
            dma_regions[i].used = 1;
            dma_regions[i].tgid = tgid;
            dma_regions[i].phys_addr = phys_addr;
            dma_regions[i].len = len;
            spin_unlock_irqrestore(&dma_lock, flags);
            return;
        }
    }
    spin_unlock_irqrestore(&dma_lock, flags);
}

int virtio_dma_region_ok(int tgid, uint64_t phys_addr, uint64_t len) {
    if (len == 0) return 1;
    if (phys_addr == 0 || phys_addr + len < phys_addr) return 0;

    uint64_t flags = spin_lock_irqsave(&dma_lock);
    for (int i = 0; i < MAX_DMA_REGIONS; i++) {
        if (dma_regions[i].used && dma_regions[i].tgid == tgid) {
            uint64_t b = dma_regions[i].phys_addr;
            uint64_t e = b + dma_regions[i].len;
            if (phys_addr >= b && (phys_addr + len) <= e) {
                spin_unlock_irqrestore(&dma_lock, flags);
                return 1;
            }
        }
    }
    spin_unlock_irqrestore(&dma_lock, flags);
    return 0;
}

static uint64_t virtio_pci_get_bar_addr(uint8_t bus, uint8_t slot, uint8_t func, uint8_t bar_index) {
    uint8_t bar_offset = 0x10 + (bar_index * 4);
    uint32_t bar_low = pci_read_config_dword(bus, slot, func, bar_offset);

    if ((bar_low & 0x06) == 0x04) {
        uint32_t bar_high = pci_read_config_dword(bus, slot, func, bar_offset + 4);
        return (((uint64_t)bar_high << 32) | (bar_low & 0xFFFFFFF0));
    }

    return (bar_low & 0xFFFFFFF0);
}

static uint32_t virtio_map_device_type(uint16_t device_id) {
    if (device_id >= 0x1040 && device_id <= 0x107F) {
        return (uint32_t)(device_id - 0x1040);
    }
    switch (device_id) {
        case 0x1000: return VIRTIO_DEV_TYPE_NET;
        case 0x1001: return VIRTIO_DEV_TYPE_BLK;
        case 0x1003: return VIRTIO_DEV_TYPE_CONSOLE;
        default:     return 0;
    }
}

static int virtio_pci_parse_caps(virtio_pci_device_t *vdev, uint8_t bus, uint8_t slot, uint8_t func) {
    vdev->bus = bus;
    vdev->slot = slot;
    vdev->func = func;
    vdev->common_cfg = 0;
    vdev->isr_cfg = 0;
    vdev->device_cfg = 0;
    vdev->notify_base_addr = 0;

    /* MEM + bus master */
    uint32_t cmd_sts = pci_read_config_dword(bus, slot, func, 0x04);
    if ((cmd_sts & 0x06) != 0x06) {
        pci_write_config_dword(bus, slot, func, 0x04, (cmd_sts & 0xFFFF) | 0x06);
    }

    uint16_t pci_status = pci_read_config_word(bus, slot, func, 0x06);
    if ((pci_status & 0x0010) == 0) return -1;

    uint8_t cap_ptr = pci_read_config_byte(bus, slot, func, 0x34);
    while (cap_ptr != 0) {
        if (cap_ptr == 0xFF) break;
        uint8_t cap_id = pci_read_config_byte(bus, slot, func, cap_ptr);
        if (cap_id == 0x09) {
            struct virtio_pci_cap cap;
            cap.cfg_type = pci_read_config_byte(bus, slot, func, cap_ptr + 3);
            cap.bar      = pci_read_config_byte(bus, slot, func, cap_ptr + 4);
            cap.offset   = pci_read_config_dword(bus, slot, func, cap_ptr + 8);
            cap.length   = pci_read_config_dword(bus, slot, func, cap_ptr + 12);

            if (cap.bar <= 5) {
                uint64_t bar_base = virtio_pci_get_bar_addr(bus, slot, func, cap.bar);
                uint64_t target_addr = bar_base + cap.offset;
                switch (cap.cfg_type) {
                    case VIRTIO_PCI_CAP_COMMON_CFG:
                        vdev->common_cfg = (volatile struct virtio_pci_common_cfg *)target_addr;
                        break;
                    case VIRTIO_PCI_CAP_ISR_CFG:
                        vdev->isr_cfg = (volatile uint8_t *)target_addr;
                        break;
                    case VIRTIO_PCI_CAP_DEVICE_CFG:
                        vdev->device_cfg = (volatile void *)target_addr;
                        break;
                    case VIRTIO_PCI_CAP_NOTIFY_CFG:
                        vdev->notify_base_addr = target_addr;
                        vdev->notify_bar = cap.bar;
                        vdev->notify_multiplier = pci_read_config_dword(bus, slot, func, cap_ptr + 16);
                        break;
                }
            }
        }
        cap_ptr = pci_read_config_byte(bus, slot, func, cap_ptr + 1);
    }

    if (!vdev->common_cfg || !vdev->isr_cfg || !vdev->notify_base_addr) return -2;
    return 0;
}

void virtio_core_init(void) {
    virtio_dev_count = 0;
    virtio_gpu_dev_index = -1;
    virtio_gpu_scanout_ready = 0;
    for (int i = 0; i < MAX_VIRTIO_DEVS; i++) {
        memset(&virtio_devs[i], 0, sizeof(virtio_pci_device_t));
        virtio_devs[i].owner_tgid = -1;
    }

    for (int bus = 0; bus < 256 && virtio_dev_count < MAX_VIRTIO_DEVS; bus++) {
        for (int slot = 0; slot < 32 && virtio_dev_count < MAX_VIRTIO_DEVS; slot++) {
            uint32_t id0 = pci_read_config_dword((uint8_t)bus, (uint8_t)slot, 0, 0x00);
            if (id0 == 0xFFFFFFFF) continue;

            uint8_t header_type = pci_read_config_byte((uint8_t)bus, (uint8_t)slot, 0, 0x0E);
            int max_func = (header_type & 0x80) ? 8 : 1;

            for (int func = 0; func < max_func && virtio_dev_count < MAX_VIRTIO_DEVS; func++) {
                uint32_t id = (func == 0) ? id0 : pci_read_config_dword((uint8_t)bus, (uint8_t)slot, (uint8_t)func, 0x00);
                if (id == 0xFFFFFFFF) continue;
                uint16_t vendor = (uint16_t)(id & 0xFFFF);
                uint16_t device = (uint16_t)((id >> 16) & 0xFFFF);
                if (vendor != VIRTIO_PCI_VENDOR_ID) continue;

                virtio_pci_device_t *vdev = &virtio_devs[virtio_dev_count];
                if (virtio_pci_parse_caps(vdev, (uint8_t)bus, (uint8_t)slot, (uint8_t)func) == 0) {
                    vdev->present = 1;
                    vdev->vendor_id = vendor;
                    vdev->device_id = device;
                    vdev->device_type = virtio_map_device_type(device);
                    vdev->owner_tgid = -1;
                    if (vdev->device_type == VIRTIO_DEV_TYPE_GPU && virtio_gpu_dev_index < 0) {
                        virtio_gpu_dev_index = virtio_dev_count;
                        my_gpu = *vdev;
                    }
                    virtio_dev_count++;
                }
            }
        }
    }
    vio_ser_puts("[vio] core_init devs=");
    vio_ser_hex((uint64_t)virtio_dev_count);
    vio_ser_puts(" gpu_idx=");
    vio_ser_hex((uint64_t)virtio_gpu_dev_index);
    vio_ser_puts("\n");
}

int virtio_hybrid_enum(uint32_t index, VirtioDevInfo *out_info) {
    if (!out_info || (int)index >= virtio_dev_count) return -1;
    virtio_pci_device_t *vdev = &virtio_devs[index];
    if (!vdev->present) return -1;

    out_info->dev_id = index;
    out_info->vendor_id = vdev->vendor_id;
    out_info->device_id = vdev->device_id;
    out_info->device_type = vdev->device_type;
    out_info->bus = vdev->bus;
    out_info->slot = vdev->slot;
    out_info->func = vdev->func;
    out_info->num_queues = (uint8_t)vdev->common_cfg->num_queues;

    vdev->common_cfg->device_feature_select = 0;
    out_info->features_low = vdev->common_cfg->device_feature;
    vdev->common_cfg->device_feature_select = 1;
    out_info->features_high = vdev->common_cfg->device_feature;
    return 0;
}

int virtio_hybrid_open(uint32_t dev_id, uint32_t feat_low, uint32_t feat_high, int tgid) {
    if ((int)dev_id >= virtio_dev_count) return -1;
    virtio_pci_device_t *vdev = &virtio_devs[dev_id];
    if (!vdev->present) return -1;
    if (vdev->owner_tgid >= 0 && vdev->owner_tgid != tgid) return -13;

    if (vdev->device_type == VIRTIO_DEV_TYPE_GPU) {
        virtio_gpu_scanout_ready = 0;
    }

    volatile struct virtio_pci_common_cfg *cfg = vdev->common_cfg;
    cfg->device_status = VIRTIO_STATUS_RESET;
    while (cfg->device_status != VIRTIO_STATUS_RESET) {
        __asm__ volatile("pause");
    }

    cfg->device_status |= VIRTIO_STATUS_ACKNOWLEDGE;
    cfg->device_status |= VIRTIO_STATUS_DRIVER;

    cfg->device_feature_select = 0;
    uint32_t host_low = cfg->device_feature;
    cfg->device_feature_select = 1;
    uint32_t host_high = cfg->device_feature;

    uint32_t drv_low = host_low & feat_low;
    if (vdev->device_type == VIRTIO_DEV_TYPE_GPU) {
        /* negotiate VIRGL if offered */
        drv_low |= (host_low & (1U << VIRTIO_GPU_F_VIRGL));
        vdev->virgl_enabled = (drv_low & (1U << VIRTIO_GPU_F_VIRGL)) ? 1 : 0;
    } else {
        vdev->virgl_enabled = 0;
    }

    cfg->driver_feature_select = 0;
    cfg->driver_feature = drv_low;
    cfg->driver_feature_select = 1;
    cfg->driver_feature = (host_high & feat_high) | (host_high & 1U);

    cfg->device_status |= VIRTIO_STATUS_FEATURES_OK;
    if ((cfg->device_status & VIRTIO_STATUS_FEATURES_OK) == 0) {
        cfg->device_status |= VIRTIO_STATUS_FAILED;
        return -4;
    }

    if (vdev->device_type == VIRTIO_DEV_TYPE_GPU) {
        vio_ser_puts("[vio] open gpu host_lo=");
        vio_ser_hex(host_low);
        vio_ser_puts(" drv_lo=");
        vio_ser_hex(drv_low);
        vio_ser_puts(" virgl=");
        vio_ser_hex(vdev->virgl_enabled);
        vio_ser_puts("\n");
    }
    vdev->owner_tgid = tgid;
    if (vdev->device_type == VIRTIO_DEV_TYPE_GPU) {
        virtio_gpu_dev_index = (int)dev_id;
        sync_gpu_mirror(vdev);
    }
    return 0;
}

int virtio_hybrid_setup_queue(uint32_t dev_id, uint16_t queue_idx, VirtioQueueUserInfo *out_q, int tgid) {
    if ((int)dev_id >= virtio_dev_count || queue_idx >= MAX_VIRTIO_QUEUES || !out_q) return -1;
    virtio_pci_device_t *vdev = &virtio_devs[dev_id];
    if (!vdev->present || (vdev->owner_tgid >= 0 && vdev->owner_tgid != tgid)) return -13;

    volatile struct virtio_pci_common_cfg *cfg = vdev->common_cfg;
    cfg->queue_select = queue_idx;
    uint16_t q_size = cfg->queue_size;
    if (q_size == 0) return -5;
    if (q_size > 256) q_size = 256;

    uint32_t desc_sz  = ((uint32_t)q_size * 16U + 4095U) & ~4095U;
    uint32_t avail_sz = (6U + (uint32_t)q_size * 2U + 4095U) & ~4095U;
    uint32_t used_sz  = (6U + (uint32_t)q_size * 8U + 4095U) & ~4095U;

    void *desc_raw = 0, *avail_raw = 0, *used_raw = 0;
    void *desc_mem  = alloc_dma_4k(desc_sz, &desc_raw);
    void *avail_mem = alloc_dma_4k(avail_sz, &avail_raw);
    void *used_mem  = alloc_dma_4k(used_sz, &used_raw);
    if (!desc_mem || !avail_mem || !used_mem) {
        if (desc_raw) free(desc_raw);
        if (avail_raw) free(avail_raw);
        if (used_raw) free(used_raw);
        return -6;
    }

    if (vm_map_user(desc_mem, desc_sz, 0) != 0 ||
        vm_map_user(avail_mem, avail_sz, 0) != 0 ||
        vm_map_user(used_mem, used_sz, 0) != 0) {
        free(desc_raw);
        free(avail_raw);
        free(used_raw);
        return -7;
    }

    virtio_queue_t *q = &vdev->queues[queue_idx];
    q->desc = (volatile struct virtq_desc *)desc_mem;
    q->avail = (volatile struct virtq_avail *)avail_mem;
    q->used = (volatile struct virtq_used *)used_mem;
    q->queue_size = q_size;
    q->last_seen_used = 0;
    q->free_head = 0;
    q->desc_raw = desc_raw;
    q->avail_raw = avail_raw;
    q->used_raw = used_raw;

    uint64_t desc_pa  = kernel_virtual_to_physical(desc_mem);
    uint64_t avail_pa = kernel_virtual_to_physical(avail_mem);
    uint64_t used_pa  = kernel_virtual_to_physical(used_mem);

    cfg->queue_size = q_size;
    cfg->queue_desc = desc_pa ? desc_pa : (uint64_t)(uintptr_t)desc_mem;
    cfg->queue_driver = avail_pa ? avail_pa : (uint64_t)(uintptr_t)avail_mem;
    cfg->queue_device = used_pa ? used_pa : (uint64_t)(uintptr_t)used_mem;
    cfg->queue_enable = 1;

    out_q->desc_va = (uint64_t)(uintptr_t)desc_mem;
    out_q->avail_va = (uint64_t)(uintptr_t)avail_mem;
    out_q->used_va = (uint64_t)(uintptr_t)used_mem;
    out_q->queue_size = q_size;

    if (vdev->device_type == VIRTIO_DEV_TYPE_GPU) {
        sync_gpu_mirror(vdev);
    }
    return 0;
}

int virtio_hybrid_ready(uint32_t dev_id, uint32_t ok, int tgid) {
    if ((int)dev_id >= virtio_dev_count) return -1;
    virtio_pci_device_t *vdev = &virtio_devs[dev_id];
    if (!vdev->present || (vdev->owner_tgid >= 0 && vdev->owner_tgid != tgid)) return -13;
    if (ok) {
        vdev->common_cfg->device_status |= VIRTIO_STATUS_DRIVER_OK;
        if (vdev->device_type == VIRTIO_DEV_TYPE_GPU) {
            virtio_gpu_dev_index = (int)dev_id;
            sync_gpu_mirror(vdev);

            vio_ser_puts("[vio] ready gpu w=");
            vio_ser_hex(g_screen_w);
            vio_ser_puts(" h=");
            vio_ser_hex(g_screen_h);
            vio_ser_puts(" fb=");
            vio_ser_hex((uint64_t)(uintptr_t)virtual_framebuffer);
            vio_ser_puts("\n");

            if (virtual_framebuffer && g_screen_w > 0 && g_screen_h > 0) {
                int sc = display_manager_init_scanout((void *)virtual_framebuffer, g_screen_w, g_screen_h);
                vio_ser_puts("[vio] init_scanout rc=");
                vio_ser_hex((uint64_t)(int64_t)sc);
                vio_ser_puts("\n");
                if (sc == 0) {
                    virtio_gpu_scanout_ready = 1;
                }
            }

            if (vdev->virgl_enabled && g_screen_w > 0 && g_screen_h > 0) {
                extern int virgl_init(uint32_t width, uint32_t height);
                int vrc = virgl_init(g_screen_w, g_screen_h);
                vio_ser_puts("[vio] virgl_init rc=");
                vio_ser_hex((uint64_t)(int64_t)vrc);
                vio_ser_puts("\n");
            }
            sync_gpu_mirror(vdev);
        }
    } else {
        if (vdev->device_type == VIRTIO_DEV_TYPE_GPU) {
            virtio_gpu_scanout_ready = 0;
        }
        vdev->common_cfg->device_status = VIRTIO_STATUS_RESET;
    }
    return 0;
}

int virtio_hybrid_kick(uint32_t dev_id, uint16_t queue_idx, uint32_t flags, int tgid) {
    if ((int)dev_id >= virtio_dev_count || queue_idx >= MAX_VIRTIO_QUEUES) return -1;
    virtio_pci_device_t *vdev = &virtio_devs[dev_id];
    if (!vdev->present || vdev->owner_tgid != tgid) return -13;

    virtio_queue_t *q = &vdev->queues[queue_idx];
    if (!q->desc || !q->avail || !q->used || q->queue_size == 0) return -2;

    /* IOMMU-style security validation: verify all descriptors in the head chain
     * point strictly to DMA buffers owned by this driver process! */
    uint16_t avail_idx = q->avail->idx;
    if (avail_idx != q->last_seen_used) {
        uint16_t ring_pos = (uint16_t)((avail_idx - 1) & (q->queue_size - 1));
        uint16_t head = q->avail->ring[ring_pos];
        uint16_t cur = head;
        for (int hops = 0; hops < q->queue_size; hops++) {
            if (cur >= q->queue_size) return -13;
            uint64_t addr = q->desc[cur].addr;
            uint32_t len  = q->desc[cur].len;
            if (!virtio_dma_region_ok(tgid, addr, len)) {
                return -13;
            }
            if (!(q->desc[cur].flags & VIRTQ_DESC_F_NEXT)) break;
            cur = q->desc[cur].next;
        }
    }

    uint64_t irq_flags = spin_lock_irqsave(&virtio_q_lock);
    uint16_t prev_used = q->used->idx;
    vdev->common_cfg->queue_select = queue_idx;
    uint16_t notify_off = vdev->common_cfg->queue_notify_off;
    uint64_t notify_addr = vdev->notify_base_addr + ((uint64_t)notify_off * vdev->notify_multiplier);
    volatile uint16_t *doorbell = (volatile uint16_t *)notify_addr;
    __asm__ volatile("mfence" : : : "memory");
    *doorbell = queue_idx;

    if (flags & 1U) {
        uint32_t spin = 0;
        while (q->used->idx == prev_used) {
            __asm__ volatile("pause");
            if (++spin > 50000000U) {
                spin_unlock_irqrestore(&virtio_q_lock, irq_flags);
                return -110;
            }
        }
        q->last_seen_used = q->used->idx;
        if (vdev->device_type == VIRTIO_DEV_TYPE_GPU) {
            my_gpu.queues[queue_idx].last_seen_used = q->last_seen_used;
        }
    }
    spin_unlock_irqrestore(&virtio_q_lock, irq_flags);
    return 0;
}

int virtio_hybrid_read_cfg(uint32_t dev_id, uint32_t offset, uint32_t len, void *out_buf) {
    if ((int)dev_id >= virtio_dev_count || !out_buf || len == 0 || len > 256) return -1;
    virtio_pci_device_t *vdev = &virtio_devs[dev_id];
    if (!vdev->present || !vdev->device_cfg) return -1;
    volatile uint8_t *cfg = (volatile uint8_t *)vdev->device_cfg;
    uint8_t *dst = (uint8_t *)out_buf;
    for (uint32_t i = 0; i < len; i++) {
        dst[i] = cfg[offset + i];
    }
    return 0;
}

/* legacy wrappers for display_manager */
int virtio_pci_init_device(virtio_pci_device_t *vdev, uint8_t bus, uint8_t slot, uint8_t func) {
    int r = virtio_pci_parse_caps(vdev, bus, slot, func);
    if (r != 0) return r;
    vdev->common_cfg->device_status = VIRTIO_STATUS_RESET;
    while (vdev->common_cfg->device_status != VIRTIO_STATUS_RESET) {
        __asm__ volatile("pause");
    }
    vdev->common_cfg->device_status |= VIRTIO_STATUS_ACKNOWLEDGE;
    vdev->common_cfg->device_status |= VIRTIO_STATUS_DRIVER;
    virtio_gpu_setup_irq(vdev);
    return 0;
}

int virtio_gpu_negotiate_features(virtio_pci_device_t *vdev) {
    volatile struct virtio_pci_common_cfg *cfg = vdev->common_cfg;
    cfg->device_feature_select = 0;
    uint32_t host_low = cfg->device_feature;
    cfg->device_feature_select = 1;
    uint32_t host_high = cfg->device_feature;
    if ((host_high & 0x00000001) == 0) {
        cfg->device_status |= VIRTIO_STATUS_FAILED;
        return -3;
    }
    if (vdev->device_type == VIRTIO_DEV_TYPE_GPU) {
        vdev->virgl_enabled = (host_low & (1U << VIRTIO_GPU_F_VIRGL)) ? 1 : 0;
    }
    cfg->driver_feature_select = 0;
    cfg->driver_feature = host_low;
    cfg->driver_feature_select = 1;
    cfg->driver_feature = host_high;
    cfg->device_status |= VIRTIO_STATUS_FEATURES_OK;
    if ((cfg->device_status & VIRTIO_STATUS_FEATURES_OK) == 0) {
        cfg->device_status |= VIRTIO_STATUS_FAILED;
        return -4;
    }
    return 0;
}

int virtio_queue_setup(virtio_pci_device_t *vdev, uint16_t queue_index) {
    volatile struct virtio_pci_common_cfg *cfg = vdev->common_cfg;
    cfg->queue_select = queue_index;
    uint16_t q_size = cfg->queue_size;
    if (q_size == 0) return -5;
    void *desc_mem  = alloc_dma_4k(q_size * 16, 0);
    void *avail_mem = alloc_dma_4k(6 + (q_size * 2), 0);
    void *used_mem  = alloc_dma_4k(6 + (q_size * 8), 0);
    if (!desc_mem || !avail_mem || !used_mem) return -6;
    virtio_queue_t *q = vdev->queues + queue_index;
    q->desc = (volatile struct virtq_desc *)desc_mem;
    q->avail = (volatile struct virtq_avail *)avail_mem;
    q->used = (volatile struct virtq_used *)used_mem;
    q->queue_size = q_size;
    q->last_seen_used = 0;
    q->free_head = 0;

    uint64_t desc_pa  = kernel_virtual_to_physical(desc_mem);
    uint64_t avail_pa = kernel_virtual_to_physical(avail_mem);
    uint64_t used_pa  = kernel_virtual_to_physical(used_mem);
    cfg->queue_desc   = desc_pa ? desc_pa : (uint64_t)(uintptr_t)desc_mem;
    cfg->queue_driver = avail_pa ? avail_pa : (uint64_t)(uintptr_t)avail_mem;
    cfg->queue_device = used_pa ? used_pa : (uint64_t)(uintptr_t)used_mem;
    cfg->queue_enable = 1;
    return 0;
}

int virtio_dev_send_command(virtio_pci_device_t *vdev, uint16_t queue_index,
                            void *cmd_buf, uint32_t cmd_len,
                            void *resp_buf, uint32_t resp_len)
{
    if (!vdev) {
        vdev = virtio_gpu_get_device();
    }
    if (!vdev || !vdev->common_cfg || queue_index >= MAX_VIRTIO_QUEUES) return -1;
    if (!cmd_buf || cmd_len == 0 || !resp_buf || resp_len == 0) return -22;

    uint64_t cmd_pa  = kernel_virtual_to_physical(cmd_buf);
    uint64_t resp_pa = kernel_virtual_to_physical(resp_buf);
    if (!cmd_pa)  cmd_pa  = (uint64_t)(uintptr_t)cmd_buf;
    if (!resp_pa) resp_pa = (uint64_t)(uintptr_t)resp_buf;

    virtio_waitq_init_once();
    if (vdev->device_type == VIRTIO_DEV_TYPE_GPU && !__atomic_load_n(&virtio_gpu_irq_registered, __ATOMIC_ACQUIRE)) {
        virtio_gpu_setup_irq(vdev);
    }

    /* serialize without cli so IRQs stay live */
    ticket_lock(&virtio_cmd_lock);

    uint64_t flags = spin_lock_irqsave(&virtio_q_lock);
    virtio_queue_t *q = vdev->queues + queue_index;
    if (!q->desc || !q->avail || !q->used || q->queue_size < 2) {
        spin_unlock_irqrestore(&virtio_q_lock, flags);
        ticket_unlock(&virtio_cmd_lock);
        return -2;
    }

    uint16_t prev_used = q->used->idx;

    q->desc[0].addr  = cmd_pa;
    q->desc[0].len   = cmd_len;
    q->desc[0].flags = VIRTQ_DESC_F_NEXT;
    q->desc[0].next  = 1;

    q->desc[1].addr  = resp_pa;
    q->desc[1].len   = resp_len;
    q->desc[1].flags = VIRTQ_DESC_F_WRITE;
    q->desc[1].next  = 0;

    q->avail->flags = 0;
    uint16_t avail_idx = q->avail->idx;
    q->avail->ring[avail_idx & (q->queue_size - 1)] = 0;
    __asm__ volatile("mfence" : : : "memory");
    q->avail->idx = avail_idx + 1;
    __asm__ volatile("mfence" : : : "memory");

    vdev->common_cfg->queue_select = queue_index;
    uint16_t notify_off = vdev->common_cfg->queue_notify_off;
    volatile uint16_t *doorbell = (volatile uint16_t *)(vdev->notify_base_addr + ((uint64_t)notify_off * vdev->notify_multiplier));
    *doorbell = queue_index;
    spin_unlock_irqrestore(&virtio_q_lock, flags);

    for (uint32_t spin = 0; spin < 4096U; spin++) {
        if (q->used->idx != prev_used) {
            goto done;
        }
        __asm__ volatile("pause");
    }

    int self_tid = sched_current_tid();
    int irqs_on = (virtio_read_rflags() & (1ULL << 9)) != 0;
    if (self_tid >= 0 && irqs_on) {
        uint64_t deadline = sched_get_total_ticks() + 500ULL;
        while (q->used->idx == prev_used) {
            wq_add(&virtio_q_waitq[queue_index], self_tid);
            sched_prepare_block_current();
            if (q->used->idx != prev_used) {
                wq_remove(&virtio_q_waitq[queue_index], self_tid);
                break;
            }
            uint64_t now = sched_get_total_ticks();
            if (now >= deadline) {
                wq_remove(&virtio_q_waitq[queue_index], self_tid);
                ticket_unlock(&virtio_cmd_lock);
                return -110;
            }
            uint64_t step = now + 2ULL;
            if (step > deadline) step = deadline;
            sched_block_current_until(step);
            wq_remove(&virtio_q_waitq[queue_index], self_tid);
        }
    } else {
        uint32_t spin = 0;
        while (q->used->idx == prev_used) {
            __asm__ volatile("pause");
            if (++spin > 5000000U) {
                ticket_unlock(&virtio_cmd_lock);
                return -110;
            }
        }
    }

done:
    flags = spin_lock_irqsave(&virtio_q_lock);
    q->last_seen_used = q->used->idx;
    if (vdev->device_type == VIRTIO_DEV_TYPE_GPU && vdev != &my_gpu) {
        my_gpu.queues[queue_index].last_seen_used = q->last_seen_used;
    }
    spin_unlock_irqrestore(&virtio_q_lock, flags);
    ticket_unlock(&virtio_cmd_lock);
    return 0;
}

