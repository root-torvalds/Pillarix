#pragma once

#include <stdint.h>
#include "virtio_pci.h"

/* VirtIO GPU 3D / VirGL control commands */
#define VIRTIO_GPU_CMD_GET_CAPSET_INFO          0x0108
#define VIRTIO_GPU_CMD_GET_CAPSET               0x0109

#define VIRTIO_GPU_CMD_CTX_CREATE               0x0200
#define VIRTIO_GPU_CMD_CTX_DESTROY              0x0201
#define VIRTIO_GPU_CMD_CTX_ATTACH_RESOURCE      0x0202
#define VIRTIO_GPU_CMD_CTX_DETACH_RESOURCE      0x0203
#define VIRTIO_GPU_CMD_RESOURCE_CREATE_3D       0x0204
#define VIRTIO_GPU_CMD_TRANSFER_TO_HOST_3D      0x0205
#define VIRTIO_GPU_CMD_TRANSFER_FROM_HOST_3D    0x0206
#define VIRTIO_GPU_CMD_SUBMIT_3D                0x0207

#define VIRTIO_GPU_RESP_OK_CAPSET_INFO          0x1102
#define VIRTIO_GPU_RESP_OK_CAPSET               0x1103

#define VIRTIO_GPU_CAPSET_VIRGL                 1
#define VIRTIO_GPU_CAPSET_VIRGL2                2
#define VIRTIO_GPU_CONTEXT_INIT_CAPSET_ID_MASK  0x000000FFU

/* Gallium / VirGL resource targets & bind flags */
#define VIRGL_TARGET_BUFFER                     0
#define VIRGL_TARGET_TEXTURE_1D                 1
#define VIRGL_TARGET_TEXTURE_2D                 2
#define VIRGL_TARGET_TEXTURE_3D                 3
#define VIRGL_TARGET_TEXTURE_CUBE               4
#define VIRGL_TARGET_TEXTURE_RECT               5

#define VIRGL_BIND_DEPTH_STENCIL                (1U << 0)
#define VIRGL_BIND_RENDER_TARGET                (1U << 1)
#define VIRGL_BIND_SAMPLER_VIEW                 (1U << 3)
#define VIRGL_BIND_VERTEX_BUFFER                (1U << 4)
#define VIRGL_BIND_INDEX_BUFFER                 (1U << 5)
#define VIRGL_BIND_CONSTANT_BUFFER              (1U << 6)
#define VIRGL_BIND_DISPLAY_TARGET               (1U << 7)
#define VIRGL_BIND_SCANOUT                      (1U << 18)
#define VIRGL_BIND_SHARED                       (1U << 20)

/* VirGL pipe formats (matching virgl_hw.h / virglrenderer) */
#define VIRGL_FORMAT_B8G8R8A8_UNORM             1
#define VIRGL_FORMAT_B8G8R8X8_UNORM             2
#define VIRGL_FORMAT_R32G32_FLOAT               29
#define VIRGL_FORMAT_R32G32B32_FLOAT            30
#define VIRGL_FORMAT_R32G32B32A32_FLOAT         31
#define VIRGL_FORMAT_R8_UNORM                   64
#define VIRGL_FORMAT_R8G8B8A8_UNORM             67
#define VIRGL_FORMAT_R8G8B8X8_UNORM             134

/* VirGL clear buffer flags */
#define VIRGL_CLEAR_DEPTH                       (1U << 0)
#define VIRGL_CLEAR_STENCIL                     (1U << 1)
#define VIRGL_CLEAR_COLOR0                      (1U << 2)
#define VIRGL_CLEAR_COLOR                       (VIRGL_CLEAR_COLOR0)

/* Gallium shader / primitive / blend / sampler constants */
#define VIRGL_SHADER_VERTEX                     0
#define VIRGL_SHADER_FRAGMENT                   1

#define VIRGL_PRIM_POINTS                       0
#define VIRGL_PRIM_LINES                        1
#define VIRGL_PRIM_LINE_LOOP                    2
#define VIRGL_PRIM_LINE_STRIP                   3
#define VIRGL_PRIM_TRIANGLES                    4
#define VIRGL_PRIM_TRIANGLE_STRIP               5
#define VIRGL_PRIM_TRIANGLE_FAN                 6

#define VIRGL_BLEND_ADD                         0
#define VIRGL_BLENDFACTOR_ONE                   1
#define VIRGL_BLENDFACTOR_SRC_ALPHA             3
#define VIRGL_BLENDFACTOR_ZERO                  17
#define VIRGL_BLENDFACTOR_INV_SRC_ALPHA         19

#define VIRGL_TEX_WRAP_CLAMP_TO_EDGE            2
#define VIRGL_TEX_FILTER_NEAREST                0
#define VIRGL_TEX_MIPFILTER_NONE                2

#define VIRGL_SWIZZLE_R                         0
#define VIRGL_SWIZZLE_G                         1
#define VIRGL_SWIZZLE_B                         2
#define VIRGL_SWIZZLE_A                         3

/* VirGL command opcodes (virgl_protocol.h) */
#define VIRGL_CCMD_NOP                          0
#define VIRGL_CCMD_CREATE_OBJECT                1
#define VIRGL_CCMD_BIND_OBJECT                  2
#define VIRGL_CCMD_DESTROY_OBJECT               3
#define VIRGL_CCMD_SET_VIEWPORT_STATE           4
#define VIRGL_CCMD_SET_FRAMEBUFFER_STATE        5
#define VIRGL_CCMD_SET_VERTEX_BUFFERS           6
#define VIRGL_CCMD_CLEAR                        7
#define VIRGL_CCMD_DRAW_VBO                     8
#define VIRGL_CCMD_RESOURCE_INLINE_WRITE        9
#define VIRGL_CCMD_SET_SAMPLER_VIEWS            10
#define VIRGL_CCMD_SET_INDEX_BUFFER             11
#define VIRGL_CCMD_SET_CONSTANT_BUFFER          12
#define VIRGL_CCMD_SET_STENCIL_REF              13
#define VIRGL_CCMD_SET_BLEND_COLOR              14
#define VIRGL_CCMD_SET_SCISSOR_STATE            15
#define VIRGL_CCMD_BLIT                         16
#define VIRGL_CCMD_RESOURCE_COPY_REGION         17
#define VIRGL_CCMD_BIND_SAMPLER_STATES          18
#define VIRGL_CCMD_BEGIN_QUERY                  19
#define VIRGL_CCMD_END_QUERY                    20
#define VIRGL_CCMD_GET_QUERY_RESULT             21
#define VIRGL_CCMD_SET_POLYGON_STIPPLE          22
#define VIRGL_CCMD_SET_CLIP_STATE               23
#define VIRGL_CCMD_SET_SAMPLE_MASK              24
#define VIRGL_CCMD_SET_STREAMOUT_TARGETS        25
#define VIRGL_CCMD_SET_RENDER_CONDITION         26
#define VIRGL_CCMD_SET_UNIFORM_BUFFER           27
#define VIRGL_CCMD_SET_SUB_CTX                  28
#define VIRGL_CCMD_CREATE_SUB_CTX               29
#define VIRGL_CCMD_DESTROY_SUB_CTX              30
#define VIRGL_CCMD_BIND_SHADER                  31

/* VirGL object types */
#define VIRGL_OBJECT_NULL                       0
#define VIRGL_OBJECT_BLEND                      1
#define VIRGL_OBJECT_RASTERIZER                 2
#define VIRGL_OBJECT_DSA                        3
#define VIRGL_OBJECT_SHADER                     4
#define VIRGL_OBJECT_VERTEX_ELEMENTS            5
#define VIRGL_OBJECT_SAMPLER_VIEW               6
#define VIRGL_OBJECT_SAMPLER_STATE              7
#define VIRGL_OBJECT_SURFACE                    8
#define VIRGL_OBJECT_QUERY                      9
#define VIRGL_OBJECT_STREAMOUT_TARGET           10

#define VIRGL_CMD0(cmd, obj, len)               (((uint32_t)(cmd)) | ((uint32_t)(obj) << 8) | ((uint32_t)(len) << 16))
#define VIRGL_CMD_MAX_DWORDS                    4096

#define VIRGL_DEFAULT_CTX_ID                    1
#define VIRGL_DEFAULT_FB_RES_ID                 3
#define VIRGL_VBO_RES_ID                        4
#define VIRGL_FONT_RES_ID                       5
#define VIRGL_DEFAULT_SURF_HANDLE               1

/* Arc / Pie / Chord modes for virgl_draw_arc */
#define VIRGL_ARC_STROKE                        0
#define VIRGL_ARC_PIE                           1
#define VIRGL_ARC_CHORD                         2

#pragma pack(push, 4)

struct virgl_gpu_box {
    uint32_t x, y, z;
    uint32_t w, h, d;
};

struct virgl_get_capset_info {
    struct virtio_gpu_ctrl_hdr hdr;
    uint32_t capset_index;
    uint32_t padding;
};

struct virgl_resp_capset_info {
    struct virtio_gpu_ctrl_hdr hdr;
    uint32_t capset_id;
    uint32_t capset_max_version;
    uint32_t capset_max_size;
    uint32_t padding;
};

struct virgl_ctx_create {
    struct virtio_gpu_ctrl_hdr hdr;
    uint32_t nlen;
    uint32_t context_init;
    char debug_name[64];
};

struct virgl_ctx_destroy {
    struct virtio_gpu_ctrl_hdr hdr;
};

struct virgl_ctx_resource {
    struct virtio_gpu_ctrl_hdr hdr;
    uint32_t resource_id;
    uint32_t padding;
};

struct virgl_resource_create_3d {
    struct virtio_gpu_ctrl_hdr hdr;
    uint32_t resource_id;
    uint32_t target;
    uint32_t format;
    uint32_t bind;
    uint32_t width;
    uint32_t height;
    uint32_t depth;
    uint32_t array_size;
    uint32_t last_level;
    uint32_t nr_samples;
    uint32_t flags;
    uint32_t padding;
};

struct virgl_transfer_host_3d {
    struct virtio_gpu_ctrl_hdr hdr;
    struct virgl_gpu_box box;
    uint64_t offset;
    uint32_t resource_id;
    uint32_t level;
    uint32_t stride;
    uint32_t layer_stride;
};

struct virgl_cmd_submit {
    struct virtio_gpu_ctrl_hdr hdr;
    uint32_t size;
    uint32_t padding;
};

#pragma pack(pop)

typedef struct {
    uint32_t data[VIRGL_CMD_MAX_DWORDS];
    uint32_t count;
} virgl_cmd_buf_t;

#ifdef __cplusplus
extern "C" {
#endif

void virgl_cmd_reset(virgl_cmd_buf_t *cb);
int  virgl_cmd_push(virgl_cmd_buf_t *cb, uint32_t val);
int  virgl_cmd_push_f32(virgl_cmd_buf_t *cb, float val);

int  virgl_init(uint32_t width, uint32_t height);
int  virgl_is_active(void);
int  virgl_is_pipeline_ready(void);
uint32_t virgl_get_fb_res_id(void);
uint32_t virgl_get_capset_id(void);

int  virgl_ctx_create(uint32_t ctx_id, uint32_t capset_id, const char *name);
int  virgl_ctx_destroy(uint32_t ctx_id);
int  virgl_ctx_attach_resource(uint32_t ctx_id, uint32_t res_id);
int  virgl_ctx_detach_resource(uint32_t ctx_id, uint32_t res_id);

int  virgl_create_resource_3d(uint32_t res_id, uint32_t target, uint32_t format,
                              uint32_t bind, uint32_t width, uint32_t height,
                              uint32_t depth, uint32_t array_size,
                              uint32_t last_level, uint32_t nr_samples,
                              uint32_t flags);

int  virgl_transfer_to_host_3d(uint32_t res_id, uint32_t level,
                               uint32_t x, uint32_t y, uint32_t z,
                               uint32_t w, uint32_t h, uint32_t d,
                               uint64_t offset, uint32_t stride);

int  virgl_transfer_from_host_3d(uint32_t res_id, uint32_t level,
                                 uint32_t x, uint32_t y, uint32_t z,
                                 uint32_t w, uint32_t h, uint32_t d,
                                 uint64_t offset, uint32_t stride);

int  virgl_submit_3d(uint32_t ctx_id, const uint32_t *cmds, uint32_t dword_count, int with_fence);

int  virgl_create_surface(uint32_t handle, uint32_t res_id, uint32_t format,
                          uint32_t level, uint32_t first_layer, uint32_t last_layer);
int  virgl_set_framebuffer(uint32_t color_surf_handle, uint32_t zstencil_surf_handle);
int  virgl_set_viewport(float x, float y, float w, float h, float min_depth, float max_depth);
int  virgl_set_scissor(uint32_t minx, uint32_t miny, uint32_t maxx, uint32_t maxy);
int  virgl_clear(float r, float g, float b, float a, uint32_t buffers);
int  virgl_draw_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                     uint8_t r, uint8_t g, uint8_t b, uint8_t a);

/* Аппаратная растеризация 2D-примитивов и текста на VirtIO GPU (VirGL) */
int  virgl_draw_point(uint32_t x, uint32_t y, uint8_t r, uint8_t g, uint8_t b, uint8_t a);
int  virgl_draw_line(int x0, int y0, int x1, int y1, uint8_t r, uint8_t g, uint8_t b, uint8_t a);
int  virgl_draw_rect_alpha(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                           uint8_t r, uint8_t g, uint8_t b, uint8_t a);
int  virgl_draw_ellipse(int x, int y, int width, int height,
                        uint8_t r, uint8_t g, uint8_t b, uint8_t a, int filled);
int  virgl_draw_rounded_rect(int x, int y, int width, int height,
                             int xRadius, int yRadius, int mode,
                             uint8_t r, uint8_t g, uint8_t b, uint8_t a, int filled);
int  virgl_draw_arc(int x, int y, int width, int height,
                    int startAngle, int spanAngle,
                    uint8_t r, uint8_t g, uint8_t b, uint8_t a, int kind);
int  virgl_draw_char(char c, uint32_t start_x, uint32_t start_y,
                     uint8_t r, uint8_t g, uint8_t b, uint8_t a);
int  virgl_draw_text(const char *str, uint32_t start_x, uint32_t start_y,
                     uint8_t r, uint8_t g, uint8_t b, uint8_t a);

int  virgl_copy_region(uint32_t src_res_id, uint32_t dst_res_id,
                       uint32_t dst_x, uint32_t dst_y,
                       uint32_t src_x, uint32_t src_y,
                       uint32_t w, uint32_t h);
int  virgl_blit(uint32_t src_res_id, uint32_t dst_res_id,
                int32_t sx, int32_t sy, int32_t sw, int32_t sh,
                int32_t dx, int32_t dy, int32_t dw, int32_t dh);
int  virgl_bind_scanout(uint32_t scanout_id, uint32_t res_id, uint32_t width, uint32_t height);
int  virgl_present(uint32_t x, uint32_t y, uint32_t w, uint32_t h);
int  virgl_consume_gpu_dirty(void);
void virgl_notify_cpu_scanout(void);
int  virgl_surface_upload(uint32_t surface_id, uint32_t tex_w, uint32_t tex_h,
                          uint32_t dx, uint32_t dy, uint32_t dw, uint32_t dh,
                          const uint32_t *pixels, uint32_t stride_px);
int  virgl_surface_blit(uint32_t surface_id,
                        int32_t sx, int32_t sy, int32_t sw, int32_t sh,
                        int32_t dx, int32_t dy, int32_t dw, int32_t dh);
int  virgl_surface_destroy(uint32_t surface_id);

#ifdef __cplusplus
}
#endif
