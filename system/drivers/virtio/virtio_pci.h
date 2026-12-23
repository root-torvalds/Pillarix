#pragma once

#include <stdint.h>
#include <stddef.h>

#define DISPLAY_WIDTH                          1920
#define DISPLAY_HEIGHT                         1080
#define GPU_RESOURCE_ID                        1

#define VIRTIO_PCI_VENDOR_ID                   0x1AF4
#define VIRTIO_PCI_DEVICE_ID_GPU               0x1050

#define VIRTIO_DEV_TYPE_NET                    1
#define VIRTIO_DEV_TYPE_BLK                    2
#define VIRTIO_DEV_TYPE_CONSOLE                3
#define VIRTIO_DEV_TYPE_GPU                    16

#define MAX_VIRTIO_DEVS                        8
#define MAX_VIRTIO_QUEUES                      4

#define VIRTIO_PCI_CAP_COMMON_CFG              1
#define VIRTIO_PCI_CAP_NOTIFY_CFG              2
#define VIRTIO_PCI_CAP_ISR_CFG                 3
#define VIRTIO_PCI_CAP_DEVICE_CFG              4
#define VIRTIO_PCI_CAP_PCI_CFG                 5

#define VIRTIO_STATUS_RESET                    0
#define VIRTIO_STATUS_ACKNOWLEDGE              1
#define VIRTIO_STATUS_DRIVER                   2
#define VIRTIO_STATUS_FEATURES_OK              8
#define VIRTIO_STATUS_DRIVER_OK                4
#define VIRTIO_STATUS_FAILED                   128

#define VIRTIO_F_VERSION_1                     32
#define VIRTIO_GPU_F_VIRGL                     0
#define VIRTIO_GPU_F_EDID                      1

#define VIRTQ_DESC_F_NEXT                      1
#define VIRTQ_DESC_F_WRITE                     2

#define VIRTIO_GPU_FLAG_FENCE                  (1U << 0)

#define VIRTIO_GPU_CMD_GET_DISPLAY_INFO        0x0100
#define VIRTIO_GPU_CMD_RESOURCE_CREATE_2D      0x0101
#define VIRTIO_GPU_CMD_RESOURCE_UNREF          0x0102
#define VIRTIO_GPU_CMD_SET_SCANOUT             0x0103
#define VIRTIO_GPU_CMD_RESOURCE_FLUSH          0x0104
#define VIRTIO_GPU_CMD_TRANSFER_TO_HOST_2D     0x0105
#define VIRTIO_GPU_CMD_RESOURCE_ATTACH_BACKING 0x0106
#define VIRTIO_GPU_CMD_RESOURCE_DETACH_BACKING 0x0107
#define VIRTIO_GPU_CMD_UPDATE_CURSOR           0x0300
#define VIRTIO_GPU_CMD_MOVE_CURSOR             0x0301
#define VIRTIO_GPU_RESP_OK_NODATA              0x1100
#define VIRTIO_GPU_RESP_OK_DISPLAY_INFO        0x1101
#define VIRTIO_GPU_FORMAT_B8G8R8A8_UNORM       1
#define VIRTIO_GPU_FORMAT_B8G8R8X8_UNORM       2

#pragma pack(push, 1)

struct virtio_pci_cap {
    uint8_t  cap_vndr;
    uint8_t  cap_next;
    uint8_t  cap_len;
    uint8_t  cfg_type;
    uint8_t  bar;
    uint8_t  id;
    uint8_t  padding[2];
    uint32_t offset;
    uint32_t length;
};

struct virtio_pci_notify_cap {
    struct virtio_pci_cap cap;
    uint32_t notify_off_multiplier;
};

struct virtio_pci_common_cfg {
    uint32_t device_feature_select;
    uint32_t device_feature;
    uint32_t driver_feature_select;
    uint32_t driver_feature;
    uint16_t config_msix_vector;
    uint16_t num_queues;
    uint8_t  device_status;
    uint8_t  config_generation;
    uint16_t queue_select;
    uint16_t queue_size;
    uint16_t queue_msix_vector;
    uint16_t queue_enable;
    uint16_t queue_notify_off;
    uint64_t queue_desc;
    uint64_t queue_driver;
    uint64_t queue_device;
    uint16_t queue_notify_data;
    uint16_t queue_reset;
};

struct virtq_desc {
    uint64_t addr;
    uint32_t len;
    uint16_t flags;
    uint16_t next;
};

struct virtq_avail {
    uint16_t flags;
    uint16_t idx;
    uint16_t ring[];
};

struct virtq_used_elem {
    uint32_t id;
    uint32_t len;
};

struct virtq_used {
    uint16_t flags;
    uint16_t idx;
    struct virtq_used_elem ring[];
};

struct __attribute__((packed, aligned(4))) virtio_gpu_ctrl_hdr {
    uint32_t type;
    uint32_t flags;
    uint64_t fence_id;
    uint32_t ctx_id;
    uint32_t padding;
};

struct __attribute__((packed, aligned(4))) virtio_gpu_resource_create_2d {
    struct virtio_gpu_ctrl_hdr hdr;
    uint32_t resource_id;
    uint32_t format;
    uint32_t width;
    uint32_t height;
};

struct __attribute__((packed, aligned(4))) virtio_gpu_mem_entry {
    uint64_t addr;
    uint32_t length;
    uint32_t padding;
};

struct __attribute__((packed, aligned(4))) virtio_gpu_resource_attach_backing {
    struct virtio_gpu_ctrl_hdr hdr;
    uint32_t resource_id;
    uint32_t nr_entries;
};

struct __attribute__((packed, aligned(4))) virtio_gpu_set_scanout {
    struct virtio_gpu_ctrl_hdr hdr;
    uint32_t r_x;
    uint32_t r_y;
    uint32_t r_width;
    uint32_t r_height;
    uint32_t scanout_id;
    uint32_t resource_id;
};

struct __attribute__((packed, aligned(4))) virtio_gpu_transfer_to_host_2d {
    struct virtio_gpu_ctrl_hdr hdr;
    uint32_t r_x;
    uint32_t r_y;
    uint32_t r_width;
    uint32_t r_height;
    uint64_t offset;
    uint32_t resource_id;
    uint32_t padding;
};

struct __attribute__((packed, aligned(4))) virtio_gpu_resource_flush {
    struct virtio_gpu_ctrl_hdr hdr;
    uint32_t r_x;
    uint32_t r_y;
    uint32_t r_width;
    uint32_t r_height;
    uint32_t resource_id;
    uint32_t padding;
};

/* Структуры ABI гибридного транспорта VirtIO для пространства пользователя */
typedef struct {
    uint32_t dev_id;
    uint16_t vendor_id;
    uint16_t device_id;
    uint32_t device_type;
    uint8_t  bus;
    uint8_t  slot;
    uint8_t  func;
    uint8_t  num_queues;
    uint32_t features_low;
    uint32_t features_high;
} VirtioDevInfo;

typedef struct {
    uint64_t desc_va;
    uint64_t avail_va;
    uint64_t used_va;
    uint16_t queue_size;
    uint16_t reserved[3];
} VirtioQueueUserInfo;

typedef struct {
    uint32_t offset;
    uint32_t len;
    uint64_t buf_va;
} VirtioCfgReq;

#pragma pack(pop)

typedef struct {
    volatile struct virtq_desc  *desc;
    volatile struct virtq_avail *avail;
    volatile struct virtq_used  *used;
    uint16_t queue_size;
    uint16_t last_seen_used;
    uint16_t free_head;
    void    *desc_raw;
    void    *avail_raw;
    void    *used_raw;
} virtio_queue_t;

typedef struct {
    uint8_t  present;
    uint8_t  bus;
    uint8_t  slot;
    uint8_t  func;
    uint16_t vendor_id;
    uint16_t device_id;
    uint32_t device_type;
    int      owner_tgid;

    volatile struct virtio_pci_common_cfg *common_cfg;
    volatile uint8_t                      *isr_cfg;
    volatile void                         *device_cfg;

    uint64_t notify_base_addr;
    uint32_t notify_multiplier;
    uint8_t  notify_bar;
    uint8_t  virgl_enabled;

    virtio_queue_t queues[MAX_VIRTIO_QUEUES];
} virtio_pci_device_t;

#ifdef __cplusplus
extern "C" {
#endif

void virtio_core_init(void);
void virtio_dma_register(int tgid, uint64_t phys_addr, uint64_t len);
int  virtio_dma_region_ok(int tgid, uint64_t phys_addr, uint64_t len);

int  virtio_hybrid_enum(uint32_t index, VirtioDevInfo *out_info);
int  virtio_hybrid_open(uint32_t dev_id, uint32_t feat_low, uint32_t feat_high, int tgid);
int  virtio_hybrid_setup_queue(uint32_t dev_id, uint16_t queue_idx, VirtioQueueUserInfo *out_q, int tgid);
int  virtio_hybrid_ready(uint32_t dev_id, uint32_t ok, int tgid);
int  virtio_hybrid_kick(uint32_t dev_id, uint16_t queue_idx, uint32_t flags, int tgid);
int  virtio_hybrid_read_cfg(uint32_t dev_id, uint32_t offset, uint32_t len, void *out_buf);

virtio_pci_device_t *virtio_gpu_get_device(void);
int  virtio_gpu_is_ready(void);
int  virtio_gpu_hw_scanout_active(void);
void virtio_gpu_set_scanout_active(int active);

int virtio_pci_init_device(virtio_pci_device_t *vdev, uint8_t bus, uint8_t slot, uint8_t func);
int virtio_gpu_negotiate_features(virtio_pci_device_t *vdev);
int virtio_queue_setup(virtio_pci_device_t *vdev, uint16_t queue_index);
int virtio_dev_send_command(virtio_pci_device_t *vdev, uint16_t queue_index, void *cmd_buf, uint32_t cmd_len, void *resp_buf, uint32_t resp_len);
int virtio_dev_send_cursor_command(void *cmd_buf, uint32_t cmd_len, void *resp_buf, uint32_t resp_len);

#ifdef __cplusplus
}
#endif
