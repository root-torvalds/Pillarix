#include "../../kernel/kernel/kernel.h"

virtio_pci_device_t my_gpu;
static virtio_pci_device_t virtio_devs[MAX_VIRTIO_DEVS];
static int virtio_dev_count = 0;
static spinlock_t virtio_q_lock = SPINLOCK_INIT;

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

    /* Включаем PCI Memory Space (бит 1) и Bus Master (бит 2) */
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
                    if (vdev->device_type == VIRTIO_DEV_TYPE_GPU && !my_gpu.common_cfg) {
                        my_gpu = *vdev;
                    }
                    virtio_dev_count++;
                }
            }
        }
    }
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
    if (vdev->owner_tgid >= 0 && vdev->owner_tgid != tgid) return -13; /* EACCES: доступ запрещен */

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

    cfg->driver_feature_select = 0;
    cfg->driver_feature = host_low & feat_low;
    cfg->driver_feature_select = 1;
    cfg->driver_feature = (host_high & feat_high) | (host_high & 1U); /* Оставляем бит VIRTIO_F_VERSION_1 */

    cfg->device_status |= VIRTIO_STATUS_FEATURES_OK;
    if ((cfg->device_status & VIRTIO_STATUS_FEATURES_OK) == 0) {
        cfg->device_status |= VIRTIO_STATUS_FAILED;
        return -4;
    }

    vdev->owner_tgid = tgid;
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
    if (!desc_mem || !avail_mem || !used_mem) return -6;

    if (vm_map_user(desc_mem, desc_sz, 0) != 0 ||
        vm_map_user(avail_mem, avail_sz, 0) != 0 ||
        vm_map_user(used_mem, used_sz, 0) != 0) {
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

    cfg->queue_size = q_size;
    cfg->queue_desc = (uint64_t)desc_mem;
    cfg->queue_driver = (uint64_t)avail_mem;
    cfg->queue_device = (uint64_t)used_mem;
    cfg->queue_enable = 1;

    out_q->desc_va = (uint64_t)desc_mem;
    out_q->avail_va = (uint64_t)avail_mem;
    out_q->used_va = (uint64_t)used_mem;
    out_q->queue_size = q_size;
    return 0;
}

int virtio_hybrid_ready(uint32_t dev_id, uint32_t ok, int tgid) {
    if ((int)dev_id >= virtio_dev_count) return -1;
    virtio_pci_device_t *vdev = &virtio_devs[dev_id];
    if (!vdev->present || (vdev->owner_tgid >= 0 && vdev->owner_tgid != tgid)) return -13;
    if (ok) {
        vdev->common_cfg->device_status |= VIRTIO_STATUS_DRIVER_OK;
        if (vdev->device_type == VIRTIO_DEV_TYPE_GPU) {
            extern int display_manager_init_hardware_cursor(void *cursor_rgba_buffer);
            my_gpu = *vdev;
            display_manager_init_hardware_cursor(0);
            vdev->queues[0].last_seen_used = my_gpu.queues[0].last_seen_used;
            vdev->queues[1].last_seen_used = my_gpu.queues[1].last_seen_used;
        }
    } else {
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
                return -13; /* Небезопасный DMA-адрес отклонен */
            }
            if (!(q->desc[cur].flags & VIRTQ_DESC_F_NEXT)) break;
            cur = q->desc[cur].next;
        }
    }

    uint64_t irq_flags = spin_lock_irqsave(&virtio_q_lock);
    vdev->common_cfg->queue_select = queue_idx;
    uint16_t notify_off = vdev->common_cfg->queue_notify_off;
    uint64_t notify_addr = vdev->notify_base_addr + ((uint64_t)notify_off * vdev->notify_multiplier);
    volatile uint16_t *doorbell = (volatile uint16_t *)notify_addr;
    __asm__ volatile("mfence" : : : "memory");
    *doorbell = queue_idx;

    if (flags & 1U) {
        uint32_t spin = 0;
        while (q->used->idx == q->last_seen_used) {
            __asm__ volatile("pause");
            if (++spin > 50000000U) {
                spin_unlock_irqrestore(&virtio_q_lock, irq_flags);
                return -110; /* ETIMEDOUT: таймаут ожидания */
            }
        }
        q->last_seen_used = q->used->idx;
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

/* Устаревшие обертки для совместимости с ядром (для быстрого пути display_manager) */
int virtio_pci_init_device(virtio_pci_device_t *vdev, uint8_t bus, uint8_t slot, uint8_t func) {
    int r = virtio_pci_parse_caps(vdev, bus, slot, func);
    if (r != 0) return r;
    vdev->common_cfg->device_status = VIRTIO_STATUS_RESET;
    while (vdev->common_cfg->device_status != VIRTIO_STATUS_RESET) {
        __asm__ volatile("pause");
    }
    vdev->common_cfg->device_status |= VIRTIO_STATUS_ACKNOWLEDGE;
    vdev->common_cfg->device_status |= VIRTIO_STATUS_DRIVER;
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
    cfg->queue_desc   = (uint64_t)desc_mem;
    cfg->queue_driver = (uint64_t)avail_mem;
    cfg->queue_device = (uint64_t)used_mem;
    cfg->queue_enable = 1;
    return 0;
}

int virtio_dev_send_command(virtio_pci_device_t *vdev, uint16_t queue_index,
                            void *cmd_buf, uint32_t cmd_len,
                            void *resp_buf, uint32_t resp_len)
{
    if (!vdev || !vdev->common_cfg) return -1;
    uint64_t flags = spin_lock_irqsave(&virtio_q_lock);
    virtio_queue_t *q = vdev->queues + queue_index;
    if (!q->desc || !q->avail || !q->used) {
        spin_unlock_irqrestore(&virtio_q_lock, flags);
        return -2;
    }
    q->desc[0].addr  = (uint64_t)cmd_buf;
    q->desc[0].len   = cmd_len;
    q->desc[0].flags = VIRTQ_DESC_F_NEXT;
    q->desc[0].next  = 1;

    q->desc[1].addr  = (uint64_t)resp_buf;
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
    volatile uint16_t *doorbell = (volatile uint16_t *)(vdev->notify_base_addr + (notify_off * vdev->notify_multiplier));
    *doorbell = queue_index;

    while (q->used->idx == q->last_seen_used) {
        __asm__ volatile("pause");
    }
    q->last_seen_used++;
    spin_unlock_irqrestore(&virtio_q_lock, flags);
    return 0;
}

int virtio_dev_send_cursor_command(void *cmd_buf, uint32_t cmd_len, void *resp_buf, uint32_t resp_len) {
    (void)resp_buf;
    (void)resp_len;
    if (!my_gpu.common_cfg) return -1001;
    virtio_queue_t *q = my_gpu.queues + 1;
    if (!q->desc || !q->avail || !q->used || q->queue_size == 0) {
        return -1001;
    }

    uint64_t flags = spin_lock_irqsave(&virtio_q_lock);
    q->desc[0].addr  = (uint64_t)cmd_buf;
    q->desc[0].len   = cmd_len;
    q->desc[0].flags = 0;
    q->desc[0].next  = 0;

    uint16_t avail_idx = q->avail->idx;
    q->avail->ring[avail_idx & (q->queue_size - 1)] = 0;
    __asm__ volatile("mfence" : : : "memory");
    q->avail->idx = avail_idx + 1;
    __asm__ volatile("mfence" : : : "memory");

    my_gpu.common_cfg->queue_select = 1;
    __asm__ volatile("mfence" : : : "memory");
    uint16_t notify_off = my_gpu.common_cfg->queue_notify_off;
    volatile uint16_t *doorbell = (volatile uint16_t *)(my_gpu.notify_base_addr + ((uint64_t)notify_off * my_gpu.notify_multiplier));
    *doorbell = 1;
    __asm__ volatile("mfence" : : : "memory");
    spin_unlock_irqrestore(&virtio_q_lock, flags);
    return 0;
}
