#pragma once

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Параметры сервисного IPC */
#define PX_SVC_MAX_SERVICES 16u
#define PX_SVC_NAME_LEN     32u
#define PX_SVC_Q_CAP        16u
#define PX_SVC_SLOT_STRIDE  262144u /* 256 КиБ на слот запроса */

/* Состояния слота запроса SVC */
#define PX_SVC_REQ_FREE        0u
#define PX_SVC_REQ_PENDING     1u
#define PX_SVC_REQ_IN_PROGRESS 2u
#define PX_SVC_REQ_DONE        3u
#define PX_SVC_REQ_DEAD        4u
#define PX_SVC_REQ_RESERVED    5u
#define PX_SVC_REQ_READING     6u

typedef struct {
    uint32_t op;
    uint32_t flags;
    uint64_t arg0;
    uint64_t arg1;
    uint64_t arg2;
    uint64_t arg3;
    uint64_t data_ptr;
    uint32_t data_len;
    uint32_t out_cap;
    uint64_t out_ptr;
    uint32_t out_len;
    uint32_t reserved;
} px_svc_msg_t;

typedef struct {
    uint32_t req_id;
    uint32_t op;
    uint64_t arg0;
    uint64_t arg1;
    uint64_t arg2;
    uint64_t arg3;
    uint32_t shm_off;
    uint32_t data_len;
    uint32_t out_cap;
    int32_t  caller_tid;
} px_svc_req_t;

typedef struct {
    int64_t  ret_val;
    uint32_t out_len;
    uint32_t reserved;
} px_svc_reply_t;

/* Операции futex (совместимы с Linux) */
#define PX_FUTEX_WAIT         0ULL
#define PX_FUTEX_WAKE         1ULL
#define PX_FUTEX_REQUEUE      3ULL
#define PX_FUTEX_CMP_REQUEUE  4ULL
#define PX_FUTEX_WAKE_OP      5ULL
#define PX_FUTEX_WAIT_BITSET  9ULL
#define PX_FUTEX_WAKE_BITSET  10ULL
#define PX_FUTEX_PRIVATE_FLAG 128ULL

/* События poll */
#define PX_POLLIN   0x0001
#define PX_POLLOUT  0x0004
#define PX_POLLERR  0x0008
#define PX_POLLHUP  0x0010
#define PX_POLLNVAL 0x0020

typedef struct {
    int32_t fd;
    int16_t events;
    int16_t revents;
} px_pollfd_t;

PX_STATIC_ASSERT(sizeof(px_svc_msg_t) == 72, "px_svc_msg_t must be 72 bytes");
PX_STATIC_ASSERT(sizeof(px_svc_req_t) == 56, "px_svc_req_t must be 56 bytes");
PX_STATIC_ASSERT(sizeof(px_svc_reply_t) == 16, "px_svc_reply_t must be 16 bytes");
PX_STATIC_ASSERT(sizeof(px_pollfd_t) == 8, "px_pollfd_t must be 8 bytes");

#ifdef __cplusplus
}
#endif
