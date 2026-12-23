#include "virtio_virgl.h"

/*
 * Заглушка VirGL на случай, если исходный virtio_virgl.c отсутствует в дереве.
 * Все проверки готовности возвращают 0, поэтому screen/print/qt и syscall_dispatch
 * корректно работают через обычный CPU framebuffer.
 */

void virgl_cmd_reset(virgl_cmd_buf_t *cb) {
    if (cb) cb->count = 0;
}

int virgl_cmd_push(virgl_cmd_buf_t *cb, uint32_t val) {
    if (!cb || cb->count >= VIRGL_CMD_MAX_DWORDS) return -1;
    cb->data[cb->count++] = val;
    return 0;
}

int virgl_cmd_push_f32(virgl_cmd_buf_t *cb, float val) {
    union { float f; uint32_t u; } u;
    u.f = val;
    return virgl_cmd_push(cb, u.u);
}

int virgl_init(uint32_t width, uint32_t height) { (void)width; (void)height; return -1; }
int virgl_is_active(void) { return 0; }
int virgl_is_pipeline_ready(void) { return 0; }
uint32_t virgl_get_fb_res_id(void) { return 0; }
uint32_t virgl_get_capset_id(void) { return 0; }

int virgl_ctx_create(uint32_t ctx_id, uint32_t capset_id, const char *name) {
    (void)ctx_id; (void)capset_id; (void)name;
    return -1;
}
int virgl_ctx_destroy(uint32_t ctx_id) { (void)ctx_id; return -1; }
int virgl_ctx_attach_resource(uint32_t ctx_id, uint32_t res_id) { (void)ctx_id; (void)res_id; return -1; }
int virgl_ctx_detach_resource(uint32_t ctx_id, uint32_t res_id) { (void)ctx_id; (void)res_id; return -1; }

int virgl_create_resource_3d(uint32_t res_id, uint32_t target, uint32_t format,
                             uint32_t bind, uint32_t width, uint32_t height,
                             uint32_t depth, uint32_t array_size,
                             uint32_t last_level, uint32_t nr_samples,
                             uint32_t flags) {
    (void)res_id; (void)target; (void)format; (void)bind;
    (void)width; (void)height; (void)depth; (void)array_size;
    (void)last_level; (void)nr_samples; (void)flags;
    return -1;
}

int virgl_transfer_to_host_3d(uint32_t res_id, uint32_t level,
                              uint32_t x, uint32_t y, uint32_t z,
                              uint32_t w, uint32_t h, uint32_t d,
                              uint64_t offset, uint32_t stride) {
    (void)res_id; (void)level; (void)x; (void)y; (void)z;
    (void)w; (void)h; (void)d; (void)offset; (void)stride;
    return -1;
}

int virgl_transfer_from_host_3d(uint32_t res_id, uint32_t level,
                                uint32_t x, uint32_t y, uint32_t z,
                                uint32_t w, uint32_t h, uint32_t d,
                                uint64_t offset, uint32_t stride) {
    (void)res_id; (void)level; (void)x; (void)y; (void)z;
    (void)w; (void)h; (void)d; (void)offset; (void)stride;
    return -1;
}

int virgl_submit_3d(uint32_t ctx_id, const uint32_t *cmds, uint32_t dword_count, int with_fence) {
    (void)ctx_id; (void)cmds; (void)dword_count; (void)with_fence;
    return -1;
}

int virgl_create_surface(uint32_t handle, uint32_t res_id, uint32_t format,
                         uint32_t level, uint32_t first_layer, uint32_t last_layer) {
    (void)handle; (void)res_id; (void)format;
    (void)level; (void)first_layer; (void)last_layer;
    return -1;
}

int virgl_set_framebuffer(uint32_t color_surf_handle, uint32_t zstencil_surf_handle) {
    (void)color_surf_handle; (void)zstencil_surf_handle;
    return -1;
}

int virgl_set_viewport(float x, float y, float w, float h, float min_depth, float max_depth) {
    (void)x; (void)y; (void)w; (void)h; (void)min_depth; (void)max_depth;
    return -1;
}

int virgl_set_scissor(uint32_t minx, uint32_t miny, uint32_t maxx, uint32_t maxy) {
    (void)minx; (void)miny; (void)maxx; (void)maxy;
    return -1;
}

int virgl_clear(float r, float g, float b, float a, uint32_t buffers) {
    (void)r; (void)g; (void)b; (void)a; (void)buffers;
    return -1;
}

int virgl_draw_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                    uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    (void)x; (void)y; (void)w; (void)h; (void)r; (void)g; (void)b; (void)a;
    return -1;
}

int virgl_draw_point(uint32_t x, uint32_t y, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    (void)x; (void)y; (void)r; (void)g; (void)b; (void)a;
    return -1;
}

int virgl_draw_line(int x0, int y0, int x1, int y1, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    (void)x0; (void)y0; (void)x1; (void)y1; (void)r; (void)g; (void)b; (void)a;
    return -1;
}

int virgl_draw_rect_alpha(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                          uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    (void)x; (void)y; (void)w; (void)h; (void)r; (void)g; (void)b; (void)a;
    return -1;
}

int virgl_draw_ellipse(int x, int y, int width, int height,
                       uint8_t r, uint8_t g, uint8_t b, uint8_t a, int filled) {
    (void)x; (void)y; (void)width; (void)height;
    (void)r; (void)g; (void)b; (void)a; (void)filled;
    return -1;
}

int virgl_draw_rounded_rect(int x, int y, int width, int height,
                            int xRadius, int yRadius, int mode,
                            uint8_t r, uint8_t g, uint8_t b, uint8_t a, int filled) {
    (void)x; (void)y; (void)width; (void)height; (void)xRadius; (void)yRadius; (void)mode;
    (void)r; (void)g; (void)b; (void)a; (void)filled;
    return -1;
}

int virgl_draw_arc(int x, int y, int width, int height,
                   int startAngle, int spanAngle,
                   uint8_t r, uint8_t g, uint8_t b, uint8_t a, int kind) {
    (void)x; (void)y; (void)width; (void)height; (void)startAngle; (void)spanAngle;
    (void)r; (void)g; (void)b; (void)a; (void)kind;
    return -1;
}

int virgl_draw_char(char c, uint32_t start_x, uint32_t start_y,
                    uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    (void)c; (void)start_x; (void)start_y; (void)r; (void)g; (void)b; (void)a;
    return -1;
}

int virgl_draw_text(const char *str, uint32_t start_x, uint32_t start_y,
                    uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    (void)str; (void)start_x; (void)start_y; (void)r; (void)g; (void)b; (void)a;
    return -1;
}

int virgl_copy_region(uint32_t src_res_id, uint32_t dst_res_id,
                      uint32_t dst_x, uint32_t dst_y,
                      uint32_t src_x, uint32_t src_y,
                      uint32_t w, uint32_t h) {
    (void)src_res_id; (void)dst_res_id; (void)dst_x; (void)dst_y;
    (void)src_x; (void)src_y; (void)w; (void)h;
    return -1;
}

int virgl_blit(uint32_t src_res_id, uint32_t dst_res_id,
               int32_t sx, int32_t sy, int32_t sw, int32_t sh,
               int32_t dx, int32_t dy, int32_t dw, int32_t dh) {
    (void)src_res_id; (void)dst_res_id;
    (void)sx; (void)sy; (void)sw; (void)sh;
    (void)dx; (void)dy; (void)dw; (void)dh;
    return -1;
}

int virgl_bind_scanout(uint32_t scanout_id, uint32_t res_id, uint32_t width, uint32_t height) {
    (void)scanout_id; (void)res_id; (void)width; (void)height;
    return -1;
}

int virgl_present(uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    (void)x; (void)y; (void)w; (void)h;
    return -1;
}

int virgl_consume_gpu_dirty(void) { return 0; }
void virgl_notify_cpu_scanout(void) {}

int virgl_surface_upload(uint32_t surface_id, uint32_t tex_w, uint32_t tex_h,
                         uint32_t dx, uint32_t dy, uint32_t dw, uint32_t dh,
                         const uint32_t *pixels, uint32_t stride_px) {
    (void)surface_id; (void)tex_w; (void)tex_h;
    (void)dx; (void)dy; (void)dw; (void)dh;
    (void)pixels; (void)stride_px;
    return -1;
}

int virgl_surface_blit(uint32_t surface_id,
                       int32_t sx, int32_t sy, int32_t sw, int32_t sh,
                       int32_t dx, int32_t dy, int32_t dw, int32_t dh) {
    (void)surface_id;
    (void)sx; (void)sy; (void)sw; (void)sh;
    (void)dx; (void)dy; (void)dw; (void)dh;
    return -1;
}

int virgl_surface_destroy(uint32_t surface_id) { (void)surface_id; return -1; }
