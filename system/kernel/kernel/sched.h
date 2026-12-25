#pragma once
#include <stdint.h>
#include "spinlock.h"

#define MAX_TASKS 128

typedef enum {
    TASK_FREE = 0,
    TASK_RUNNABLE,
    TASK_ZOMBIE,
    TASK_BLOCKED,
    TASK_DYING
} task_state_t;

typedef enum {
    PRIO_INTERACTIVE = 0,
    PRIO_NORMAL      = 1,
    PRIO_BATCH       = 2
} task_prio_t;

typedef struct {
    int id;
    int cpu_id;
    int is_user;
    task_state_t state;
    uint64_t rsp;
    uint64_t kstack_top;
    uint64_t user_mem_base;
    uint64_t user_mem_size;
    uint64_t exit_code;
    uint64_t ticks_used;
    char name[32];
} task_info_t;

#if defined(__cplusplus)
static_assert(sizeof(task_info_t) == 96, "task_info_t ABI size must be 96 bytes");
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(task_info_t) == 96, "task_info_t ABI size must be 96 bytes");
#endif

/* Очередь ожидания (wait-queue) для блокирующих примитивов ядра без busy-yield. */
typedef struct {
    ticket_lock_t lock;
    int count;
    int tids[MAX_TASKS];
} wait_queue_t;

#define WAIT_QUEUE_INIT { TICKET_LOCK_INIT, 0, { 0 } }

void wq_init(wait_queue_t* wq);
void wq_add(wait_queue_t* wq, int tid);
void wq_remove(wait_queue_t* wq, int tid);
int wq_wake_one(wait_queue_t* wq);
int wq_wake_all(wait_queue_t* wq);

void init_scheduler(void);
uint64_t sched_tick(uint64_t current_rsp);
uint64_t sched_yield_c(uint64_t current_rsp);
uint64_t sched_resched_ipi(uint64_t current_rsp);
void sched_yield(void);
int sched_set_task_prio(int tid, int prio);

int sched_spawn_kthread(const char* name, void (*entry)(uint64_t arg), uint64_t arg);
int sched_spawn_user(const char* name, uint64_t entry, uint64_t user_rsp,
                     uint64_t mem_base, uint64_t mem_size);
int sched_clone_user_thread(uint64_t child_rsp, uint64_t tls_base, int has_tls);
int sched_fork_user_process(void);
uint64_t sched_wait(int task_id);
void sched_exit_current(uint64_t code);
void sched_exit_group(uint64_t code);
int sched_reap_dead_tasks(void);

int sched_current_tid(void);
int sched_current_tgid(void);
void sched_set_current_fs_base(uint64_t base);
uint64_t sched_get_current_fs_base(void);
void sched_set_task_fs_base(int tid, uint64_t base);
void sched_set_task_cr3(int tid, uint64_t cr3);
void sched_set_task_exe_path(int tid, const char* path);
int sched_current_exe_path(char* out, int max_len);
void sched_set_user_heap(int tid, uint64_t heap_start, uint64_t heap_end);
int sched_current_heap_bounds(uint64_t* start_out, uint64_t* end_out);
int sched_current_user_bounds(uint64_t* base_out, uint64_t* size_out);

void sched_prepare_block_current(void);
void sched_block_current(void);
void sched_block_current_until(uint64_t wake_tick);
int sched_wake_task(int tid);

uint64_t sched_get_total_ticks(void);
int sched_get_cpu_task_count(int cpu_id);
uint64_t sched_get_cpu_ticks(int cpu_id);
int sched_snapshot_tasks(task_info_t* out, int max_items);
int sched_snapshot_tasks_user(uint64_t user_out, int max_items);
