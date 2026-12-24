#include <stdint.h>
#include "display_manager.h"
#include "../drivers/amdgpu/amdgpu_dce.h"
#include "../drivers/virtio/virtio_pci.h"

#define DM_SCREEN_RESOURCE_ID                  1
#define DM_CURSOR_RESOURCE_ID                  2

#define DM_CMD_RESOURCE_CREATE_2D              VIRTIO_GPU_CMD_RESOURCE_CREATE_2D
#define DM_CMD_RESOURCE_ATTACH_BACKING         VIRTIO_GPU_CMD_RESOURCE_ATTACH_BACKING
#define DM_CMD_SET_SCANOUT                     VIRTIO_GPU_CMD_SET_SCANOUT
#define DM_CMD_TRANSFER_TO_HOST_2D             VIRTIO_GPU_CMD_TRANSFER_TO_HOST_2D
#define DM_CMD_RESOURCE_FLUSH                  VIRTIO_GPU_CMD_RESOURCE_FLUSH
#define DM_CMD_UPDATE_CURSOR                   VIRTIO_GPU_CMD_UPDATE_CURSOR
#define DM_CMD_MOVE_CURSOR                     VIRTIO_GPU_CMD_MOVE_CURSOR
#define DM_RESP_OK_NODATA                      VIRTIO_GPU_RESP_OK_NODATA
#define DM_FLAG_FENCE                          VIRTIO_GPU_FLAG_FENCE

extern uint64_t kernel_virtual_to_physical(void *virtual_addr);
extern uint32_t g_screen_w;
extern uint32_t g_screen_h;
extern int mouse_x;
extern int mouse_y;
extern void vio_ser_puts(const char *str);
extern void vio_ser_hex(uint64_t val);

__attribute__((aligned(4096))) static uint8_t hardware_cursor_buffer[64 * 64 * 4];
static uint64_t cursor_fence_counter = 1;
static uint64_t dm_fence_counter = 1;
static uint32_t dm_fb_w = 0;
static uint32_t dm_fb_h = 0;

#pragma pack(push, 4)

struct dm_transfer_to_host_2d {
    uint32_t type; uint32_t flags; uint64_t fence_id; uint32_t ctx_id; uint32_t hdr_padding;
    uint32_t rx; uint32_t ry; uint32_t rwidth; uint32_t rheight;
    uint64_t offset; uint32_t resource_id; uint32_t padding;
};

struct dm_resource_flush {
    uint32_t type; uint32_t flags; uint64_t fence_id; uint32_t ctx_id; uint32_t hdr_padding;
    uint32_t rx; uint32_t ry; uint32_t rwidth; uint32_t rheight;
    uint32_t resource_id; uint32_t padding;
};

struct dm_update_cursor {
    uint32_t type; uint32_t flags; uint64_t fence_id; uint32_t ctx_id; uint32_t hdr_padding;
    uint32_t scanout_id; uint32_t x; uint32_t y; uint32_t pos_padding;
    uint32_t resource_id; uint32_t hot_x; uint32_t hot_y; uint32_t padding;
};

struct dm_attach_packet {
    struct virtio_gpu_resource_attach_backing attach;
    struct virtio_gpu_mem_entry entry;
};

#pragma pack(pop)

/* Статические DMA-совместимые буферы команд (вместо стековых переменных) */
__attribute__((aligned(16))) static struct dm_update_cursor global_dma_cursor_cmd;
__attribute__((aligned(16))) static struct virtio_gpu_resource_create_2d g_cmd_c2d;
__attribute__((aligned(16))) static struct dm_attach_packet g_cmd_attach;
__attribute__((aligned(16))) static struct virtio_gpu_set_scanout g_cmd_scanout;
__attribute__((aligned(16))) static struct dm_transfer_to_host_2d g_cmd_trans;
__attribute__((aligned(16))) static struct dm_resource_flush g_cmd_flush;
__attribute__((aligned(16))) static struct virtio_gpu_ctrl_hdr g_resp_hdr;

static void dm_zero(void *ptr, uint32_t len) {
    uint8_t *p = (uint8_t *)ptr;
    for (uint32_t i = 0; i < len; i++) {
        p[i] = 0;
    }
}

int display_manager_init_scanout(void *fb_addr, uint32_t width, uint32_t height) {
    virtio_pci_device_t *gpu = virtio_gpu_get_device();
    if (!gpu || !fb_addr || width == 0 || height == 0) {
        return -1;
    }

    uint64_t fb_phys = kernel_virtual_to_physical(fb_addr);
    if (!fb_phys) {
        fb_phys = (uint64_t)(uintptr_t)fb_addr;
    }
    uint64_t fb_bytes = (uint64_t)width * (uint64_t)height * 4ULL;
    if (fb_bytes > 0xFFFFFFFFULL) {
        return -2;
    }

    /* 1. Создаем 2D-ресурс основного экрана на стороне хост-GPU */
    dm_zero(&g_cmd_c2d, sizeof(g_cmd_c2d));
    dm_zero(&g_resp_hdr, sizeof(g_resp_hdr));
    g_cmd_c2d.hdr.type = DM_CMD_RESOURCE_CREATE_2D;
    g_cmd_c2d.resource_id = DM_SCREEN_RESOURCE_ID;
    g_cmd_c2d.format = VIRTIO_GPU_FORMAT_B8G8R8X8_UNORM;
    g_cmd_c2d.width = width;
    g_cmd_c2d.height = height;

    int status = virtio_dev_send_command(gpu, 0, &g_cmd_c2d, sizeof(g_cmd_c2d), &g_resp_hdr, sizeof(g_resp_hdr));
    if (status != 0 || g_resp_hdr.type != DM_RESP_OK_NODATA) {
        /* Fallback на B8G8R8A8_UNORM если хост предпочитает его */
        dm_zero(&g_resp_hdr, sizeof(g_resp_hdr));
        g_cmd_c2d.format = VIRTIO_GPU_FORMAT_B8G8R8A8_UNORM;
        status = virtio_dev_send_command(gpu, 0, &g_cmd_c2d, sizeof(g_cmd_c2d), &g_resp_hdr, sizeof(g_resp_hdr));
        if (status != 0 || g_resp_hdr.type != DM_RESP_OK_NODATA) {
            vio_ser_puts("[dm] FAIL c2d st="); vio_ser_hex((uint64_t)(int64_t)status); vio_ser_puts(" resp="); vio_ser_hex(g_resp_hdr.type); vio_ser_puts("\n"); return -3;
        }
    }

    /* 2. Привязываем память virtual_framebuffer к ресурсу GPU (zero-copy backing) */
    dm_zero(&g_cmd_attach, sizeof(g_cmd_attach));
    dm_zero(&g_resp_hdr, sizeof(g_resp_hdr));
    g_cmd_attach.attach.hdr.type = DM_CMD_RESOURCE_ATTACH_BACKING;
    g_cmd_attach.attach.resource_id = DM_SCREEN_RESOURCE_ID;
    g_cmd_attach.attach.nr_entries = 1;
    g_cmd_attach.entry.addr = fb_phys;
    g_cmd_attach.entry.length = (uint32_t)fb_bytes;

    status = virtio_dev_send_command(gpu, 0, &g_cmd_attach, sizeof(g_cmd_attach), &g_resp_hdr, sizeof(g_resp_hdr));
    if (status != 0 || g_resp_hdr.type != DM_RESP_OK_NODATA) {
        vio_ser_puts("[dm] FAIL attach st="); vio_ser_hex((uint64_t)(int64_t)status); vio_ser_puts(" resp="); vio_ser_hex(g_resp_hdr.type); vio_ser_puts("\n"); return -4;
    }

    /* 3. Привязываем ресурс к scanout 0 (вывод на монитор полностью через GPU) */
    dm_zero(&g_cmd_scanout, sizeof(g_cmd_scanout));
    dm_zero(&g_resp_hdr, sizeof(g_resp_hdr));
    g_cmd_scanout.hdr.type = DM_CMD_SET_SCANOUT;
    g_cmd_scanout.r_x = 0;
    g_cmd_scanout.r_y = 0;
    g_cmd_scanout.r_width = width;
    g_cmd_scanout.r_height = height;
    g_cmd_scanout.scanout_id = 0;
    g_cmd_scanout.resource_id = DM_SCREEN_RESOURCE_ID;

    status = virtio_dev_send_command(gpu, 0, &g_cmd_scanout, sizeof(g_cmd_scanout), &g_resp_hdr, sizeof(g_resp_hdr));
    if (status != 0 || g_resp_hdr.type != DM_RESP_OK_NODATA) {
        vio_ser_puts("[dm] FAIL scanout st="); vio_ser_hex((uint64_t)(int64_t)status); vio_ser_puts(" resp="); vio_ser_hex(g_resp_hdr.type); vio_ser_puts("\n"); return -5;
    }

    dm_fb_w = width;
    dm_fb_h = height;

    /* 4. Выполняем первичный перенос кадра и flush на GPU */
    if (display_manager_update_region(0, 0, width, height) != 0) {
        return -6;
    }

    virtio_gpu_set_scanout_active(1);
    return 0;
}

int display_manager_init_hardware_cursor(void *cursor_rgba_buffer) {
    (void)cursor_rgba_buffer;
    virtio_pci_device_t *gpu = virtio_gpu_get_device();
    if (!gpu) return -1;

    static const char cursor16[16][16] = {
     {1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0}, {1,1,0,0,0,0,0,0,0,0,0,0,0,0,0,0},
     {1,2,1,0,0,0,0,0,0,0,0,0,0,0,0,0}, {1,2,2,1,0,0,0,0,0,0,0,0,0,0,0,0},
     {1,2,2,2,1,0,0,0,0,0,0,0,0,0,0,0}, {1,2,2,2,2,1,0,0,0,0,0,0,0,0,0,0},
     {1,2,2,2,2,2,1,0,0,0,0,0,0,0,0,0}, {1,2,2,2,2,2,2,1,0,0,0,0,0,0,0,0},
     {1,2,2,2,2,2,2,2,1,0,0,0,0,0,0,0}, {1,2,2,2,2,2,1,1,1,1,0,0,0,0,0,0},
     {1,2,2,1,2,2,1,0,0,0,0,0,0,0,0,0}, {1,2,1,0,1,2,2,1,0,0,0,0,0,0,0,0},
     {1,1,0,0,1,2,2,1,0,0,0,0,0,0,0,0}, {0,0,0,0,0,1,2,2,1,0,0,0,0,0,0,0},
     {0,0,0,0,0,1,2,2,1,0,0,0,0,0,0,0}, {0,0,0,0,0,0,1,1,0,0,0,0,0,0,0,0}
    };

    dm_zero(hardware_cursor_buffer, sizeof(hardware_cursor_buffer));

    for (int y = 0; y < 16; y++) {
        for (int x = 0; x < 16; x++) {
            uint32_t byte_index = (uint32_t)((y * 64 * 4) + (x * 4));
            char val = cursor16[y][x];
            if (val == 1) {
                hardware_cursor_buffer[byte_index + 0] = 0x00;
                hardware_cursor_buffer[byte_index + 1] = 0x00;
                hardware_cursor_buffer[byte_index + 2] = 0x00;
                hardware_cursor_buffer[byte_index + 3] = 0xFF;
            } else if (val == 2) {
                hardware_cursor_buffer[byte_index + 0] = 0xFF;
                hardware_cursor_buffer[byte_index + 1] = 0xFF;
                hardware_cursor_buffer[byte_index + 2] = 0xFF;
                hardware_cursor_buffer[byte_index + 3] = 0xFF;
            }
        }
    }

    int status;
    dm_zero(&global_dma_cursor_cmd, sizeof(global_dma_cursor_cmd));

    dm_zero(&g_cmd_c2d, sizeof(g_cmd_c2d));
    dm_zero(&g_resp_hdr, sizeof(g_resp_hdr));
    g_cmd_c2d.hdr.type = DM_CMD_RESOURCE_CREATE_2D;
    g_cmd_c2d.resource_id = DM_CURSOR_RESOURCE_ID;
    g_cmd_c2d.format = VIRTIO_GPU_FORMAT_B8G8R8A8_UNORM;
    g_cmd_c2d.width = 64;
    g_cmd_c2d.height = 64;

    status = virtio_dev_send_command(gpu, 0, &g_cmd_c2d, sizeof(g_cmd_c2d), &g_resp_hdr, sizeof(g_resp_hdr));
    if (status != 0 || g_resp_hdr.type != DM_RESP_OK_NODATA) return -1;

    dm_zero(&g_cmd_attach, sizeof(g_cmd_attach));
    dm_zero(&g_resp_hdr, sizeof(g_resp_hdr));
    g_cmd_attach.attach.hdr.type = DM_CMD_RESOURCE_ATTACH_BACKING;
    g_cmd_attach.attach.resource_id = DM_CURSOR_RESOURCE_ID;
    g_cmd_attach.attach.nr_entries = 1;
    g_cmd_attach.entry.addr = kernel_virtual_to_physical(hardware_cursor_buffer);
    if (!g_cmd_attach.entry.addr) {
        g_cmd_attach.entry.addr = (uint64_t)(uintptr_t)hardware_cursor_buffer;
    }
    g_cmd_attach.entry.length = 64 * 64 * 4;

    status = virtio_dev_send_command(gpu, 0, &g_cmd_attach, sizeof(g_cmd_attach), &g_resp_hdr, sizeof(g_resp_hdr));
    if (status != 0 || g_resp_hdr.type != DM_RESP_OK_NODATA) return -2;

    dm_zero(&g_cmd_trans, sizeof(g_cmd_trans));
    dm_zero(&g_resp_hdr, sizeof(g_resp_hdr));
    g_cmd_trans.type = DM_CMD_TRANSFER_TO_HOST_2D;
    g_cmd_trans.rx = 0; g_cmd_trans.ry = 0; g_cmd_trans.rwidth = 64; g_cmd_trans.rheight = 64;
    g_cmd_trans.offset = 0;
    g_cmd_trans.resource_id = DM_CURSOR_RESOURCE_ID;

    status = virtio_dev_send_command(gpu, 0, &g_cmd_trans, sizeof(g_cmd_trans), &g_resp_hdr, sizeof(g_resp_hdr));
    if (status != 0 || g_resp_hdr.type != DM_RESP_OK_NODATA) return -3;

    uint32_t init_x = (uint32_t)(mouse_x >= 0 ? mouse_x : 0);
    uint32_t init_y = (uint32_t)(mouse_y >= 0 ? mouse_y : 0);

    global_dma_cursor_cmd.type = DM_CMD_UPDATE_CURSOR;
    global_dma_cursor_cmd.flags = DM_FLAG_FENCE;
    global_dma_cursor_cmd.fence_id = cursor_fence_counter++;
    global_dma_cursor_cmd.scanout_id = 0;
    global_dma_cursor_cmd.x = init_x;
    global_dma_cursor_cmd.y = init_y;
    global_dma_cursor_cmd.resource_id = DM_CURSOR_RESOURCE_ID;
    global_dma_cursor_cmd.hot_x = 0;
    global_dma_cursor_cmd.hot_y = 0;

    status = virtio_dev_send_cursor_command(&global_dma_cursor_cmd, sizeof(global_dma_cursor_cmd), &g_resp_hdr, sizeof(g_resp_hdr));

    global_dma_cursor_cmd.type = DM_CMD_MOVE_CURSOR;
    global_dma_cursor_cmd.fence_id = cursor_fence_counter++;
    virtio_dev_send_cursor_command(&global_dma_cursor_cmd, sizeof(global_dma_cursor_cmd), &g_resp_hdr, sizeof(g_resp_hdr));

    return status;
}

int display_manager_move_cursor(uint32_t x, uint32_t y) {
    if (amdgpu_dce_is_active()) {
        return amdgpu_dce_move_cursor_active(x, y);
    }
    if (!virtio_gpu_is_ready()) return -1;

    global_dma_cursor_cmd.type = DM_CMD_MOVE_CURSOR;
    global_dma_cursor_cmd.flags = 0;
    global_dma_cursor_cmd.fence_id = 0;
    global_dma_cursor_cmd.scanout_id = 0;
    global_dma_cursor_cmd.x = x;
    global_dma_cursor_cmd.y = y;
    global_dma_cursor_cmd.hot_x = 0;
    global_dma_cursor_cmd.hot_y = 0;

    return virtio_dev_send_cursor_command(&global_dma_cursor_cmd, sizeof(global_dma_cursor_cmd), &g_resp_hdr, sizeof(g_resp_hdr));
}

int display_manager_update_region(uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    virtio_pci_device_t *gpu = virtio_gpu_get_device();
    if (!gpu) return -1;

    uint32_t fb_w = (dm_fb_w > 0) ? dm_fb_w : g_screen_w;
    uint32_t fb_h = (dm_fb_h > 0) ? dm_fb_h : g_screen_h;
    if (fb_w == 0 || fb_h == 0) return -1;

    if (x >= fb_w || y >= fb_h || w == 0 || h == 0) return 0;
    if (x + w > fb_w) w = fb_w - x;
    if (y + h > fb_h) h = fb_h - y;

    dm_zero(&g_cmd_trans, sizeof(g_cmd_trans));
    dm_zero(&g_resp_hdr, sizeof(g_resp_hdr));

    g_cmd_trans.type = DM_CMD_TRANSFER_TO_HOST_2D;
    g_cmd_trans.flags = DM_FLAG_FENCE;
    g_cmd_trans.fence_id = dm_fence_counter++;
    g_cmd_trans.rx = x;
    g_cmd_trans.ry = y;
    g_cmd_trans.rwidth = w;
    g_cmd_trans.rheight = h;
    g_cmd_trans.offset = (uint64_t)(((uint64_t)y * (uint64_t)fb_w + (uint64_t)x) * 4ULL);
    g_cmd_trans.resource_id = DM_SCREEN_RESOURCE_ID;

    int status = virtio_dev_send_command(gpu, 0, &g_cmd_trans, sizeof(g_cmd_trans), &g_resp_hdr, sizeof(g_resp_hdr));
    if (status != 0 || g_resp_hdr.type != DM_RESP_OK_NODATA) return -2;

    dm_zero(&g_cmd_flush, sizeof(g_cmd_flush));
    dm_zero(&g_resp_hdr, sizeof(g_resp_hdr));

    g_cmd_flush.type = DM_CMD_RESOURCE_FLUSH;
    g_cmd_flush.rx = x;
    g_cmd_flush.ry = y;
    g_cmd_flush.rwidth = w;
    g_cmd_flush.rheight = h;
    g_cmd_flush.resource_id = DM_SCREEN_RESOURCE_ID;

    status = virtio_dev_send_command(gpu, 0, &g_cmd_flush, sizeof(g_cmd_flush), &g_resp_hdr, sizeof(g_resp_hdr));
    if (status != 0 || g_resp_hdr.type != DM_RESP_OK_NODATA) return -3;

    return 0;
}

int display_manager_flush_full(void) {
    uint32_t fb_w = (dm_fb_w > 0) ? dm_fb_w : g_screen_w;
    uint32_t fb_h = (dm_fb_h > 0) ? dm_fb_h : g_screen_h;
    return display_manager_update_region(0, 0, fb_w, fb_h);
}
