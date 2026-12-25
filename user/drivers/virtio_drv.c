#define PX_USER_GFX
#include "../px.h"
#include "drv_proto.h"

#define VIRTIO_DEV_BLK      2
#define VIRTIO_DEV_GPU      16
#define VIRTQ_DESC_NEXT     1
#define VIRTQ_DESC_WRITE    2
#define VIRTIO_BLK_IN       0
#define VIRTIO_BLK_OUT      1
#define VIRTIO_GPU_GET_INFO      0x0100
#define VIRTIO_GPU_CMD_FLUSH     0x0104
#define VIRTIO_GPU_CMD_TRANSFER  0x0105
#define VIRTIO_GPU_RESP_OK_INFO  0x1101
#define VIRTIO_GPU_RESP_OK_NONE  0x1100
#define VIRTIO_GPU_FLAG_FENCE    1U
#define VIRTIO_GPU_MAX_SCANOUTS  16
#define SVC_Q_CAP                16
#define SVC_SLOT_STRIDE          262144


typedef struct __attribute__((packed)) {
    uint64_t addr;
    uint32_t len;
    uint16_t flags;
    uint16_t next;
} VirtqDesc;

typedef struct __attribute__((packed)) {
    uint16_t flags;
    uint16_t idx;
    uint16_t ring[];
} VirtqAvail;

typedef struct __attribute__((packed)) {
    uint32_t type;
    uint32_t reserved;
    uint64_t sector;
} VirtioBlkHdr;

typedef struct __attribute__((packed)) {
    uint32_t type;
    uint32_t flags;
    uint64_t fence_id;
    uint32_t ctx_id;
    uint32_t padding;
} VirtioGpuHdr;

typedef struct __attribute__((packed)) {
    uint32_t x;
    uint32_t y;
    uint32_t width;
    uint32_t height;
} VirtioGpuRect;

typedef struct __attribute__((packed)) {
    VirtioGpuRect r;
    uint32_t enabled;
    uint32_t flags;
} VirtioGpuDisplayOne;

typedef struct __attribute__((packed)) {
    VirtioGpuHdr hdr;
    VirtioGpuDisplayOne pmodes[VIRTIO_GPU_MAX_SCANOUTS];
} VirtioGpuRespDisplayInfo;

typedef struct __attribute__((packed)) {
    VirtioGpuHdr hdr;
    VirtioGpuRect r;
    uint64_t offset;
    uint32_t resource_id;
    uint32_t padding;
} VirtioGpuTransfer2d;

typedef struct __attribute__((packed)) {
    VirtioGpuHdr hdr;
    VirtioGpuRect r;
    uint32_t resource_id;
    uint32_t padding;
} VirtioGpuFlush;

typedef struct __attribute__((packed)) {
    uint32_t width;
    uint32_t height;
    uint32_t scanout_enabled;
    uint32_t ready;
} DrvGpuInfo;

static int blk_dev = -1;
static uint64_t blk_sectors = 0;
static PxVirtioQueueInfo blk_q;
static uint8_t* blk_dma = 0;
static uint64_t blk_dma_phys = 0;

static int gpu_dev = -1;
static PxVirtioQueueInfo gpu_q0, gpu_q1;
static uint8_t* gpu_dma = 0;
static uint64_t gpu_dma_phys = 0;
static uint32_t gpu_width = 0;
static uint32_t gpu_height = 0;
static uint32_t gpu_scanout_enabled = 0;
static uint64_t gpu_fence = 1;

static void memzero(void* p, uint32_t n) {
    uint8_t* b = (uint8_t*)p;
    for (uint32_t i = 0; i < n; i++) b[i] = 0;
}

static int gpu_cmd(const void* cmd, uint32_t cmd_len, void* resp, uint32_t resp_len) {
    if (gpu_dev < 0 || !gpu_dma || gpu_q0.queue_size < 2 || cmd_len > 2048 || resp_len > 2048) return -1;

    uint8_t* cb = gpu_dma;
    uint8_t* rb = gpu_dma + 2048;
    const uint8_t* src = (const uint8_t*)cmd;
    for (uint32_t i = 0; i < cmd_len; i++) cb[i] = src[i];
    memzero(rb, resp_len);

    volatile VirtqDesc* desc = (volatile VirtqDesc*)gpu_q0.desc_va;
    volatile VirtqAvail* avail = (volatile VirtqAvail*)gpu_q0.avail_va;

    desc[0].addr = gpu_dma_phys;
    desc[0].len = cmd_len;
    desc[0].flags = VIRTQ_DESC_NEXT;
    desc[0].next = 1;

    desc[1].addr = gpu_dma_phys + 2048;
    desc[1].len = resp_len;
    desc[1].flags = VIRTQ_DESC_WRITE;
    desc[1].next = 0;

    uint16_t idx = avail->idx;
    avail->ring[idx & (gpu_q0.queue_size - 1)] = 0;
    __asm__ volatile("mfence" ::: "memory");
    avail->idx = idx + 1;
    __asm__ volatile("mfence" ::: "memory");

    int rc = sys_vio_kick((uint32_t)gpu_dev, 0, 1);
    if (rc != 0) return rc;

    uint8_t* dst = (uint8_t*)resp;
    for (uint32_t i = 0; i < resp_len; i++) dst[i] = rb[i];
    return 0;
}

static int blk_rw(int write, uint64_t lba, uint32_t count, uint8_t* buf) {
    if (blk_dev < 0 || !blk_dma || count == 0) return -19;

    uint32_t done = 0;
    while (done < count) {
        uint32_t chunk = (count - done > 64) ? 64 : (count - done);
        uint32_t bytes = chunk * 512U;

        VirtioBlkHdr* hdr = (VirtioBlkHdr*)blk_dma;
        uint8_t* data = blk_dma + 64;
        volatile uint8_t* status = (volatile uint8_t*)(blk_dma + 64 + 32768);

        hdr->type = write ? VIRTIO_BLK_OUT : VIRTIO_BLK_IN;
        hdr->reserved = 0;
        hdr->sector = lba + done;
        *status = 0xFF;

        if (write) {
            const uint8_t* s = buf + done * 512U;
            for (uint32_t i = 0; i < bytes; i++) data[i] = s[i];
        }

        volatile VirtqDesc* desc = (volatile VirtqDesc*)blk_q.desc_va;
        volatile VirtqAvail* avail = (volatile VirtqAvail*)blk_q.avail_va;

        desc[0].addr = blk_dma_phys;
        desc[0].len = sizeof(VirtioBlkHdr);
        desc[0].flags = VIRTQ_DESC_NEXT;
        desc[0].next = 1;

        desc[1].addr = blk_dma_phys + 64;
        desc[1].len = bytes;
        desc[1].flags = VIRTQ_DESC_NEXT | (write ? 0 : VIRTQ_DESC_WRITE);
        desc[1].next = 2;

        desc[2].addr = blk_dma_phys + 64 + 32768;
        desc[2].len = 1;
        desc[2].flags = VIRTQ_DESC_WRITE;
        desc[2].next = 0;

        uint16_t idx = avail->idx;
        avail->ring[idx & (blk_q.queue_size - 1)] = 0;
        __asm__ volatile("mfence" ::: "memory");
        avail->idx = idx + 1;
        __asm__ volatile("mfence" ::: "memory");

        if (sys_vio_kick((uint32_t)blk_dev, 0, 1) != 0 || *status != 0)
            return -5;

        if (!write) {
            uint8_t* d = buf + done * 512U;
            for (uint32_t i = 0; i < bytes; i++) d[i] = data[i];
        }
        done += chunk;
    }
    return 0;
}

static void probe_virtio(void) {
    PxVirtioDevInfo info;
    for (uint32_t i = 0; i < 8; i++) {
        if (sys_vio_enum(i, &info) != 0) break;

        if (info.device_type == VIRTIO_DEV_BLK && blk_dev < 0) {
            if (sys_vio_open(info.dev_id, 0, 0) == 0 &&
                sys_vio_setup_queue(info.dev_id, 0, &blk_q) == 0 &&
                sys_vio_ready(info.dev_id, 1) == 0) {
                blk_dev = (int)info.dev_id;
                sys_vio_dev_cfg(info.dev_id, 0, 8, &blk_sectors);
                blk_dma = (uint8_t*)sys_dma_alloc(40960);
                if (blk_dma) blk_dma_phys = sys_virt_to_phys(blk_dma);
            }
        } else if (info.device_type == VIRTIO_DEV_GPU && gpu_dev < 0) {
            /* Запрашиваем VIRTIO_GPU_F_VIRGL (бит 0) для активации 3D-стека при поддержке хостом */
            uint32_t gpu_req_feat = (info.features_low & 1U);
            if (sys_vio_open(info.dev_id, gpu_req_feat, 0) == 0 &&
                sys_vio_setup_queue(info.dev_id, 0, &gpu_q0) == 0 &&
                sys_vio_setup_queue(info.dev_id, 1, &gpu_q1) == 0 &&
                sys_vio_ready(info.dev_id, 1) == 0) {
                gpu_dev = (int)info.dev_id;
                gpu_dma = (uint8_t*)sys_dma_alloc(8192);
                if (gpu_dma) gpu_dma_phys = sys_virt_to_phys(gpu_dma);

                VirtioGpuHdr req;
                VirtioGpuRespDisplayInfo resp;
                memzero(&req, sizeof(req));
                memzero(&resp, sizeof(resp));
                req.type = VIRTIO_GPU_GET_INFO;
                if (gpu_cmd(&req, sizeof(req), &resp, sizeof(resp)) == 0 &&
                    resp.hdr.type == VIRTIO_GPU_RESP_OK_INFO) {
                    for (uint32_t m = 0; m < VIRTIO_GPU_MAX_SCANOUTS; m++) {
                        if (resp.pmodes[m].enabled &&
                            resp.pmodes[m].r.width > 0 &&
                            resp.pmodes[m].r.height > 0) {
                            gpu_width = resp.pmodes[m].r.width;
                            gpu_height = resp.pmodes[m].r.height;
                            gpu_scanout_enabled = 1;
                            break;
                        }
                    }
                }
            }
        }
    }
}

int main(int argc, char** argv) {
    (void)argc; (void)argv;

    probe_virtio();
    if (blk_dev < 0 && gpu_dev < 0) return 0;

    int shm_id = sys_shm_alloc(SVC_Q_CAP * SVC_SLOT_STRIDE);
    if (shm_id < 0) return -1;
    uint8_t* shm = (uint8_t*)sys_shm_map(shm_id);
    if (!shm) return -2;

    int svc = sys_svc_register(blk_dev >= 0 ? "blk.virtio" : "gpu.virtio", shm_id);
    if (svc < 0) return -3;

    PxSvcReq req;
    for (;;) {
        if (sys_svc_recv(svc, &req) != 0) {
            sys_sleep_ms(1);
            continue;
        }
        if (req.shm_off > (SVC_Q_CAP - 1) * SVC_SLOT_STRIDE) {
            sys_svc_reply(svc, req.req_id, -22, 0);
            continue;
        }
        uint8_t* slot = shm + req.shm_off;
        int64_t ret = -22;
        uint32_t out_len = 0;

        if (blk_dev >= 0) {
            if (req.op == BLK_OP_READ_SECTORS) {
                if (req.arg1 > 0 && req.arg1 <= (SVC_SLOT_STRIDE / 512ULL) &&
                    req.arg0 < blk_sectors && req.arg1 <= (blk_sectors - req.arg0)) {
                    uint64_t bytes = req.arg1 * 512ULL;
                    if (bytes <= req.out_cap) {
                        ret = blk_rw(0, req.arg0, (uint32_t)req.arg1, slot);
                        if (ret == 0) out_len = (uint32_t)bytes;
                    }
                }
            } else if (req.op == BLK_OP_WRITE_SECTORS) {
                if (req.arg1 > 0 && req.arg1 <= (SVC_SLOT_STRIDE / 512ULL) &&
                    req.arg0 < blk_sectors && req.arg1 <= (blk_sectors - req.arg0)) {
                    uint64_t bytes = req.arg1 * 512ULL;
                    if (bytes <= req.data_len)
                        ret = blk_rw(1, req.arg0, (uint32_t)req.arg1, slot);
                }
            } else if (req.op == BLK_OP_INFO && req.out_cap >= sizeof(DrvBlkInfo) && sizeof(DrvBlkInfo) <= SVC_SLOT_STRIDE) {
                DrvBlkInfo info;
                memzero(&info, sizeof(info));
                info.total_sectors = blk_sectors;
                info.sector_size = 512;
                info.driver_type = BLK_DRV_VIRTIO;
                const char* m = "VirtIO Block Device";
                for (int i = 0; m[i]; i++) info.model[i] = m[i];
                uint8_t* p = (uint8_t*)&info;
                for (uint32_t i = 0; i < sizeof(info); i++) slot[i] = p[i];
                out_len = sizeof(info);
                ret = 0;
            }
        } else if (gpu_dev >= 0) {
            if (req.op == GPU_OP_INFO && req.out_cap >= sizeof(DrvGpuInfo) && sizeof(DrvGpuInfo) <= SVC_SLOT_STRIDE) {
                DrvGpuInfo gi;
                memzero(&gi, sizeof(gi));
                gi.width = gpu_width;
                gi.height = gpu_height;
                gi.scanout_enabled = gpu_scanout_enabled;
                gi.ready = 1;
                uint8_t* p = (uint8_t*)&gi;
                for (uint32_t i = 0; i < sizeof(gi); i++) slot[i] = p[i];
                out_len = sizeof(gi);
                ret = 0;
            } else if (req.op == GPU_OP_FLUSH && gpu_width > 0 && gpu_height > 0) {
                uint32_t x = (uint32_t)(req.arg0 >> 32);
                uint32_t y = (uint32_t)(req.arg0 & 0xFFFFFFFFULL);
                uint32_t w = (uint32_t)(req.arg1 >> 32);
                uint32_t h = (uint32_t)(req.arg1 & 0xFFFFFFFFULL);
                if (w == 0 || h == 0) {
                    x = 0; y = 0; w = gpu_width; h = gpu_height;
                }
                if (x < gpu_width && y < gpu_height) {
                    if (x + w > gpu_width) w = gpu_width - x;
                    if (y + h > gpu_height) h = gpu_height - y;
                    VirtioGpuTransfer2d tr;
                    VirtioGpuFlush fl;
                    VirtioGpuHdr rsp;
                    memzero(&tr, sizeof(tr));
                    memzero(&rsp, sizeof(rsp));
                    tr.hdr.type = VIRTIO_GPU_CMD_TRANSFER;
                    tr.hdr.flags = VIRTIO_GPU_FLAG_FENCE;
                    tr.hdr.fence_id = gpu_fence++;
                    tr.r.x = x; tr.r.y = y; tr.r.width = w; tr.r.height = h;
                    tr.offset = ((uint64_t)y * (uint64_t)gpu_width + (uint64_t)x) * 4ULL;
                    tr.resource_id = 1;
                    if (gpu_cmd(&tr, sizeof(tr), &rsp, sizeof(rsp)) == 0 &&
                        rsp.type == VIRTIO_GPU_RESP_OK_NONE) {
                        memzero(&fl, sizeof(fl));
                        memzero(&rsp, sizeof(rsp));
                        fl.hdr.type = VIRTIO_GPU_CMD_FLUSH;
                        fl.r.x = x; fl.r.y = y; fl.r.width = w; fl.r.height = h;
                        fl.resource_id = 1;
                        if (gpu_cmd(&fl, sizeof(fl), &rsp, sizeof(rsp)) == 0 &&
                            rsp.type == VIRTIO_GPU_RESP_OK_NONE) {
                            ret = 0;
                        }
                    }
                }
            }
        }

        sys_svc_reply(svc, req.req_id, ret, out_len);
    }
}
