#include <cstddef>
#include <cstdint>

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
static_assert(sizeof(px_plx_header_t) == 16, "px_plx_header_t size");
static_assert(offsetof(px_plx_header_t, mem_size) == 8, "px_plx_header_t.mem_size");
static_assert(offsetof(px_plx_header_t, flags) == 12, "px_plx_header_t.flags");

/* proc.h */
static_assert(sizeof(px_task_info_t) == 96, "px_task_info_t size");
static_assert(offsetof(px_task_info_t, _reserved0) == 16, "px_task_info_t._reserved0");
static_assert(offsetof(px_task_info_t, _reserved1) == 24, "px_task_info_t._reserved1");
static_assert(offsetof(px_task_info_t, user_mem_base) == 32, "px_task_info_t.user_mem_base");
static_assert(offsetof(px_task_info_t, name) == 64, "px_task_info_t.name");

static_assert(sizeof(px_cpu_info_t) == 16, "px_cpu_info_t size");
static_assert(offsetof(px_cpu_info_t, ticks) == 8, "px_cpu_info_t.ticks");

/* mm.h */
static_assert(sizeof(px_shm_desc_t) == 24, "px_shm_desc_t size");
static_assert(offsetof(px_shm_desc_t, size) == 8, "px_shm_desc_t.size");
static_assert(offsetof(px_shm_desc_t, generation) == 16, "px_shm_desc_t.generation");

/* ipc.h */
static_assert(sizeof(px_svc_msg_t) == 72, "px_svc_msg_t size");
static_assert(offsetof(px_svc_msg_t, arg0) == 8, "px_svc_msg_t.arg0");
static_assert(offsetof(px_svc_msg_t, data_ptr) == 40, "px_svc_msg_t.data_ptr");
static_assert(offsetof(px_svc_msg_t, out_ptr) == 56, "px_svc_msg_t.out_ptr");
static_assert(offsetof(px_svc_msg_t, out_len) == 64, "px_svc_msg_t.out_len");
static_assert(offsetof(px_svc_msg_t, reserved) == 68, "px_svc_msg_t.reserved");

static_assert(sizeof(px_svc_req_t) == 56, "px_svc_req_t size");
static_assert(offsetof(px_svc_req_t, arg0) == 8, "px_svc_req_t.arg0");
static_assert(offsetof(px_svc_req_t, shm_off) == 40, "px_svc_req_t.shm_off");
static_assert(offsetof(px_svc_req_t, caller_tid) == 52, "px_svc_req_t.caller_tid");

static_assert(sizeof(px_svc_reply_t) == 16, "px_svc_reply_t size");
static_assert(offsetof(px_svc_reply_t, out_len) == 8, "px_svc_reply_t.out_len");
static_assert(offsetof(px_svc_reply_t, reserved) == 12, "px_svc_reply_t.reserved");

static_assert(sizeof(px_pollfd_t) == 8, "px_pollfd_t size");
static_assert(offsetof(px_pollfd_t, events) == 4, "px_pollfd_t.events");
static_assert(offsetof(px_pollfd_t, revents) == 6, "px_pollfd_t.revents");

/* gfx.h */
static_assert(sizeof(px_screen_info_t) == 16, "px_screen_info_t size");
static_assert(sizeof(px_gfx_args_t) == 20, "px_gfx_args_t size");
static_assert(sizeof(px_round_rect_args_t) == 32, "px_round_rect_args_t size");
static_assert(sizeof(px_arc_args_t) == 28, "px_arc_args_t size");
static_assert(sizeof(px_text_args_t) == 24, "px_text_args_t size");
static_assert(offsetof(px_text_args_t, _pad) == 20, "px_text_args_t._pad");
static_assert(sizeof(px_virgl_upload_args_t) == 40, "px_virgl_upload_args_t size");
static_assert(offsetof(px_virgl_upload_args_t, pixels) == 32, "px_virgl_upload_args_t.pixels");
static_assert(sizeof(px_virgl_blit_args_t) == 36, "px_virgl_blit_args_t size");

/* proto/compositor.h */
static_assert(sizeof(PxProtoMsg) == 96, "PxProtoMsg size");
static_assert(offsetof(PxProtoMsg, param) == 28, "PxProtoMsg.param");
static_assert(offsetof(PxProtoMsg, text) == 32, "PxProtoMsg.text");

/* proto/keymap.h */
static_assert(sizeof(px_key_event_t) == 16, "px_key_event_t size");
static_assert(offsetof(px_key_event_t, mods) == 4, "px_key_event_t.mods");
static_assert(offsetof(px_key_event_t, flags) == 8, "px_key_event_t.flags");
static_assert(offsetof(px_key_event_t, _pad0) == 12, "px_key_event_t._pad0");

int main() {
    return 0;
}
