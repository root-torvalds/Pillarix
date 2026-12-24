#pragma once

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PX_MAX_TASKS     128u
#define PX_TASK_NAME_LEN 32u

/* Состояния задачи */
#define PX_TASK_FREE     0u
#define PX_TASK_RUNNABLE 1u
#define PX_TASK_ZOMBIE   2u
#define PX_TASK_BLOCKED  3u
#define PX_TASK_DYING    4u

/* Приоритеты планировщика */
#define PX_PRIO_INTERACTIVE 0u
#define PX_PRIO_NORMAL      1u
#define PX_PRIO_BATCH       2u

/* Флаги clone (совместимы с Linux x86_64) */
#define PX_CLONE_VM             0x00000100ULL
#define PX_CLONE_THREAD         0x00010000ULL
#define PX_CLONE_SETTLS         0x00080000ULL
#define PX_CLONE_PARENT_SETTID  0x00100000ULL
#define PX_CLONE_CHILD_CLEARTID 0x00200000ULL
#define PX_CLONE_CHILD_SETTID   0x01000000ULL

/* Снимок информации о задаче для user-space (без утечки ядерных адресов) */
typedef struct {
    int32_t  id;
    int32_t  cpu_id;
    int32_t  is_user;
    uint32_t state;
    uint64_t _reserved0;    /* ранее rsp — не экспортируется */
    uint64_t _reserved1;    /* ранее kstack_top — не экспортируется */
    uint64_t user_mem_base;
    uint64_t user_mem_size;
    uint64_t exit_code;
    uint64_t ticks_used;
    char     name[PX_TASK_NAME_LEN];
} px_task_info_t;

typedef struct {
    uint32_t cpu_id;
    uint32_t task_count;
    uint64_t ticks;
} px_cpu_info_t;

PX_STATIC_ASSERT(sizeof(px_task_info_t) == 96, "px_task_info_t must be 96 bytes");
PX_STATIC_ASSERT(sizeof(px_cpu_info_t) == 16, "px_cpu_info_t must be 16 bytes");

#ifdef __cplusplus
}
#endif
