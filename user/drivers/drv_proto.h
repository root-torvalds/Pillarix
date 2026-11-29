#pragma once
#include <stdint.h>

#define BLK_OP_READ_SECTORS   1
#define BLK_OP_WRITE_SECTORS  2
#define BLK_OP_INFO           3

#define BLK_DRV_IDE           1
#define BLK_DRV_VIRTIO        2
#define BLK_DRV_AHCI          3

typedef struct __attribute__((packed)) {
    uint64_t total_sectors;
    uint32_t sector_size;
    uint32_t driver_type;
    char     model[48];
} DrvBlkInfo;

#define GPU_OP_INFO           1
#define GPU_OP_FLUSH          2
#define GPU_OP_MOVE_CURSOR    3
