#include <stddef.h>
#include <stdint.h>

#define PX_UAPI_NO_INLINE_SYSCALL 1
#include "uapi/errno.h"
#include "uapi/gfx.h"
#include "uapi/ipc.h"
#include "uapi/mm.h"
#include "uapi/proc.h"
#include "uapi/proto/compositor.h"
#include "uapi/proto/keymap.h"
#include "uapi/syscall.h"
#include "uapi/types.h"

/* syscall.h */
PX_STATIC_ASSERT(sizeof(px_plx_header_t) == 16, "px_plx_header_t size");
PX_STATIC_ASSERT(offsetof(px_plx_header_t, magic) == 0, "px_plx_header_t.magic");
PX_STATIC_ASSERT(offsetof(px_plx_header_t, entry) == 4, "px_plx_header_t.entry");
PX_STATIC_ASSERT(offsetof(px_plx_header_t, mem_size) == 8, "px_plx_header_t.mem_size");
PX_STATIC_ASSERT(offsetof(px_plx_header_t, flags) == 12, "px_plx_header_t.flags");

/* proc.h */
PX_STATIC_ASSERT(sizeof(px_task_info_t) == 96, "px_task_info_t size");
PX_STATIC_ASSERT(offsetof(px_task_info_t, id) == 0, "px_task_info_t.id");
PX_STATIC_ASSERT(offsetof(px_task_info_t, cpu_id) == 4, "px_task_info_t.cpu_id");
PX_STATIC_ASSERT(offsetof(px_task_info_t, is_user) == 8, "px_task_info_t.is_user");
PX_STATIC_ASSERT(offsetof(px_task_info_t, state) == 12, "px_task_info_t.state");
PX_STATIC_ASSERT(offsetof(px_task_info_t, _reserved0) == 16, "px_task_info_t._reserved0");
PX_STATIC_ASSERT(offsetof(px_task_info_t, _reserved1) == 24, "px_task_info_t._reserved1");
PX_STATIC_ASSERT(offsetof(px_task_info_t, user_mem_base) == 32, "px_task_info_t.user_mem_base");
PX_STATIC_ASSERT(offsetof(px_task_info_t, user_mem_size) == 40, "px_task_info_t.user_mem_size");
PX_STATIC_ASSERT(offsetof(px_task_info_t, exit_code) == 48, "px_task_info_t.exit_code");
PX_STATIC_ASSERT(offsetof(px_task_info_t, ticks_used) == 56, "px_task_info_t.ticks_used");
PX_STATIC_ASSERT(offsetof(px_task_info_t, name) == 64, "px_task_info_t.name");

PX_STATIC_ASSERT(sizeof(px_cpu_info_t) == 16, "px_cpu_info_t size");
PX_STATIC_ASSERT(offsetof(px_cpu_info_t, cpu_id) == 0, "px_cpu_info_t.cpu_id");
PX_STATIC_ASSERT(offsetof(px_cpu_info_t, task_count) == 4, "px_cpu_info_t.task_count");
PX_STATIC_ASSERT(offsetof(px_cpu_info_t, ticks) == 8, "px_cpu_info_t.ticks");

/* mm.h */
PX_STATIC_ASSERT(sizeof(px_shm_desc_t) == 24, "px_shm_desc_t size");
PX_STATIC_ASSERT(offsetof(px_shm_desc_t, id) == 0, "px_shm_desc_t.id");
PX_STATIC_ASSERT(offsetof(px_shm_desc_t, flags) == 4, "px_shm_desc_t.flags");
PX_STATIC_ASSERT(offsetof(px_shm_desc_t, size) == 8, "px_shm_desc_t.size");
PX_STATIC_ASSERT(offsetof(px_shm_desc_t, generation) == 16, "px_shm_desc_t.generation");

/* ipc.h */
PX_STATIC_ASSERT(sizeof(px_svc_msg_t) == 72, "px_svc_msg_t size");
PX_STATIC_ASSERT(offsetof(px_svc_msg_t, op) == 0, "px_svc_msg_t.op");
PX_STATIC_ASSERT(offsetof(px_svc_msg_t, flags) == 4, "px_svc_msg_t.flags");
PX_STATIC_ASSERT(offsetof(px_svc_msg_t, arg0) == 8, "px_svc_msg_t.arg0");
PX_STATIC_ASSERT(offsetof(px_svc_msg_t, arg1) == 16, "px_svc_msg_t.arg1");
PX_STATIC_ASSERT(offsetof(px_svc_msg_t, arg2) == 24, "px_svc_msg_t.arg2");
PX_STATIC_ASSERT(offsetof(px_svc_msg_t, arg3) == 32, "px_svc_msg_t.arg3");
PX_STATIC_ASSERT(offsetof(px_svc_msg_t, data_ptr) == 40, "px_svc_msg_t.data_ptr");
PX_STATIC_ASSERT(offsetof(px_svc_msg_t, data_len) == 48, "px_svc_msg_t.data_len");
PX_STATIC_ASSERT(offsetof(px_svc_msg_t, out_cap) == 52, "px_svc_msg_t.out_cap");
PX_STATIC_ASSERT(offsetof(px_svc_msg_t, out_ptr) == 56, "px_svc_msg_t.out_ptr");
PX_STATIC_ASSERT(offsetof(px_svc_msg_t, out_len) == 64, "px_svc_msg_t.out_len");
PX_STATIC_ASSERT(offsetof(px_svc_msg_t, reserved) == 68, "px_svc_msg_t.reserved");

PX_STATIC_ASSERT(sizeof(px_svc_req_t) == 56, "px_svc_req_t size");
PX_STATIC_ASSERT(offsetof(px_svc_req_t, req_id) == 0, "px_svc_req_t.req_id");
PX_STATIC_ASSERT(offsetof(px_svc_req_t, op) == 4, "px_svc_req_t.op");
PX_STATIC_ASSERT(offsetof(px_svc_req_t, arg0) == 8, "px_svc_req_t.arg0");
PX_STATIC_ASSERT(offsetof(px_svc_req_t, arg1) == 16, "px_svc_req_t.arg1");
PX_STATIC_ASSERT(offsetof(px_svc_req_t, arg2) == 24, "px_svc_req_t.arg2");
PX_STATIC_ASSERT(offsetof(px_svc_req_t, arg3) == 32, "px_svc_req_t.arg3");
PX_STATIC_ASSERT(offsetof(px_svc_req_t, shm_off) == 40, "px_svc_req_t.shm_off");
PX_STATIC_ASSERT(offsetof(px_svc_req_t, data_len) == 44, "px_svc_req_t.data_len");
PX_STATIC_ASSERT(offsetof(px_svc_req_t, out_cap) == 48, "px_svc_req_t.out_cap");
PX_STATIC_ASSERT(offsetof(px_svc_req_t, caller_tid) == 52, "px_svc_req_t.caller_tid");

PX_STATIC_ASSERT(sizeof(px_svc_reply_t) == 16, "px_svc_reply_t size");
PX_STATIC_ASSERT(offsetof(px_svc_reply_t, ret_val) == 0, "px_svc_reply_t.ret_val");
PX_STATIC_ASSERT(offsetof(px_svc_reply_t, out_len) == 8, "px_svc_reply_t.out_len");
PX_STATIC_ASSERT(offsetof(px_svc_reply_t, reserved) == 12, "px_svc_reply_t.reserved");

PX_STATIC_ASSERT(sizeof(px_pollfd_t) == 8, "px_pollfd_t size");
PX_STATIC_ASSERT(offsetof(px_pollfd_t, fd) == 0, "px_pollfd_t.fd");
PX_STATIC_ASSERT(offsetof(px_pollfd_t, events) == 4, "px_pollfd_t.events");
PX_STATIC_ASSERT(offsetof(px_pollfd_t, revents) == 6, "px_pollfd_t.revents");

/* gfx.h */
PX_STATIC_ASSERT(sizeof(px_screen_info_t) == 16, "px_screen_info_t size");
PX_STATIC_ASSERT(offsetof(px_screen_info_t, pitch) == 8, "px_screen_info_t.pitch");
PX_STATIC_ASSERT(offsetof(px_screen_info_t, bpp) == 12, "px_screen_info_t.bpp");

PX_STATIC_ASSERT(sizeof(px_gfx_args_t) == 20, "px_gfx_args_t size");
PX_STATIC_ASSERT(offsetof(px_gfx_args_t, r) == 16, "px_gfx_args_t.r");
PX_STATIC_ASSERT(offsetof(px_gfx_args_t, al) == 19, "px_gfx_args_t.al");

PX_STATIC_ASSERT(sizeof(px_round_rect_args_t) == 32, "px_round_rect_args_t size");
PX_STATIC_ASSERT(offsetof(px_round_rect_args_t, mode) == 24, "px_round_rect_args_t.mode");
PX_STATIC_ASSERT(offsetof(px_round_rect_args_t, a) == 31, "px_round_rect_args_t.a");

PX_STATIC_ASSERT(sizeof(px_arc_args_t) == 28, "px_arc_args_t size");
PX_STATIC_ASSERT(offsetof(px_arc_args_t, start_angle) == 16, "px_arc_args_t.start_angle");
PX_STATIC_ASSERT(offsetof(px_arc_args_t, a) == 27, "px_arc_args_t.a");

PX_STATIC_ASSERT(sizeof(px_text_args_t) == 24, "px_text_args_t size");
PX_STATIC_ASSERT(offsetof(px_text_args_t, text) == 0, "px_text_args_t.text");
PX_STATIC_ASSERT(offsetof(px_text_args_t, x) == 8, "px_text_args_t.x");
PX_STATIC_ASSERT(offsetof(px_text_args_t, r) == 16, "px_text_args_t.r");
PX_STATIC_ASSERT(offsetof(px_text_args_t, _pad) == 20, "px_text_args_t._pad");

PX_STATIC_ASSERT(sizeof(px_virgl_upload_args_t) == 40, "px_virgl_upload_args_t size");
PX_STATIC_ASSERT(offsetof(px_virgl_upload_args_t, stride_px) == 28, "px_virgl_upload_args_t.stride_px");
PX_STATIC_ASSERT(offsetof(px_virgl_upload_args_t, pixels) == 32, "px_virgl_upload_args_t.pixels");

PX_STATIC_ASSERT(sizeof(px_virgl_blit_args_t) == 36, "px_virgl_blit_args_t size");
PX_STATIC_ASSERT(offsetof(px_virgl_blit_args_t, dx) == 20, "px_virgl_blit_args_t.dx");
PX_STATIC_ASSERT(offsetof(px_virgl_blit_args_t, dh) == 32, "px_virgl_blit_args_t.dh");

/* proto/compositor.h */
PX_STATIC_ASSERT(sizeof(PxProtoMsg) == 96, "PxProtoMsg size");
PX_STATIC_ASSERT(offsetof(PxProtoMsg, magic) == 0, "PxProtoMsg.magic");
PX_STATIC_ASSERT(offsetof(PxProtoMsg, type) == 4, "PxProtoMsg.type");
PX_STATIC_ASSERT(offsetof(PxProtoMsg, flags) == 6, "PxProtoMsg.flags");
PX_STATIC_ASSERT(offsetof(PxProtoMsg, win_id) == 8, "PxProtoMsg.win_id");
PX_STATIC_ASSERT(offsetof(PxProtoMsg, x) == 12, "PxProtoMsg.x");
PX_STATIC_ASSERT(offsetof(PxProtoMsg, y) == 16, "PxProtoMsg.y");
PX_STATIC_ASSERT(offsetof(PxProtoMsg, w) == 20, "PxProtoMsg.w");
PX_STATIC_ASSERT(offsetof(PxProtoMsg, h) == 24, "PxProtoMsg.h");
PX_STATIC_ASSERT(offsetof(PxProtoMsg, param) == 28, "PxProtoMsg.param");
PX_STATIC_ASSERT(offsetof(PxProtoMsg, text) == 32, "PxProtoMsg.text");

/* proto/keymap.h */
PX_STATIC_ASSERT(sizeof(px_key_event_t) == 16, "px_key_event_t size");
PX_STATIC_ASSERT(offsetof(px_key_event_t, scancode) == 0, "px_key_event_t.scancode");
PX_STATIC_ASSERT(offsetof(px_key_event_t, mods) == 4, "px_key_event_t.mods");
PX_STATIC_ASSERT(offsetof(px_key_event_t, flags) == 8, "px_key_event_t.flags");
PX_STATIC_ASSERT(offsetof(px_key_event_t, _pad0) == 12, "px_key_event_t._pad0");

int main(void) {
    return 0;
}
