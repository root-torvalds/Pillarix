#include <stdint.h>
#include "kernel.h"

#define TASK_KSTACK_SIZE (16 * 1024)

extern void posix_cleanup_task(int tid);
extern void exec_release_task_slot(int tid);

/*
 * EEVDF с отдельными очередями на CPU и work stealing.
 * Порядок локов не нарушать:
 * task_table_lock -> runqueue_lock[cpu] -> mm_rwlock[slot] -> shm_lock -> futex_bucket_lock -> fd_lock
 */
typedef struct {
    int id;
    int tgid;
    int cpu_id;
    int is_user;
    int wake_pending;
    int on_cpu;              /* крутится на каком-то CPU */
    int needs_reap;          /* добить уже без лока */
    int zombie_after_reap;   /* лидер стал зомби */
    int in_rq;               /* висит в runqueues[cpu_id] */
    int rq_prev;
    int rq_next;
    task_state_t state;
    uint64_t rsp;
    uint64_t kstack_top;
    uint64_t user_mem_base;
    uint64_t user_mem_size;
    uint64_t user_heap_start;
    uint64_t user_heap_end;
    uint64_t fs_base;
    uint64_t cr3;
    uint64_t exit_code;
    uint64_t ticks_used;
    uint64_t sleep_until_tick;
    char name[32];
    char exe_path[256];

    uint64_t vruntime;
    uint64_t weight;         /* 2048 интеракт, 1024 обычн, 512 фон */
    uint32_t slice_left;
    uint32_t base_slice;
    uint32_t boost_ticks;
    uint8_t  prio;
} task_t;

typedef struct __attribute__((aligned(64))) {
    ticket_lock_t lock;
    int head;
    int tail;
    int count;
    int cur_tid;
    volatile int need_resched;
    uint64_t idle_rsp;
    uint64_t ticks;
    uint64_t min_vruntime;
    uint64_t weighted_load;
} per_cpu_rq_t;

static task_t tasks[MAX_TASKS];
static uint8_t task_kstacks[MAX_TASKS][TASK_KSTACK_SIZE] __attribute__((aligned(16)));

static ticket_lock_t task_table_lock = TICKET_LOCK_INIT;
static per_cpu_rq_t runqueues[MAX_CPUS];

static int sched_ready = 0;
static uint64_t kernel_cr3 = 0;
static int reaper_tid = -1;
static volatile int reap_pending = 0;
static volatile int sleeping_count = 0;

static wait_queue_t exit_waitq = WAIT_QUEUE_INIT;

static inline uint64_t read_cr3_reg(void) {
    uint64_t v;
    __asm__ volatile("mov %%cr3, %0" : "=r"(v));
    return v;
}

static inline void switch_cr3_if_needed(uint64_t target) {
    if (target == 0) return;
    uint64_t cur = read_cr3_reg();
    if (cur != target) {
        __asm__ volatile("mov %0, %%cr3" :: "r"(target) : "memory");
    }
}

static void copy_name(char* dst, const char* src) {
    int i = 0;
    if (src) {
        while (src[i] != '\0' && i < 31) {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = '\0';
}

static int str_eq_prefix(const char* s, const char* pfx) {
    int i = 0;
    while (pfx[i]) {
        if (s[i] != pfx[i]) return 0;
        i++;
    }
    return 1;
}

static int str_contains(const char* s, const char* needle) {
    if (!s || !needle || !needle[0]) return 0;
    for (int i = 0; s[i] != '\0'; i++) {
        int j = 0;
        while (needle[j] != '\0' && s[i + j] == needle[j]) j++;
        if (needle[j] == '\0') return 1;
    }
    return 0;
}

static int is_interactive_name(const char* name) {
    if (!name) return 0;
    if (str_eq_prefix(name, "/de") || str_eq_prefix(name, "de")) return 1;
    if (str_eq_prefix(name, "/px_compositor") || str_eq_prefix(name, "px_compositor")) return 1;
    if (str_eq_prefix(name, "/pillarix_shell") || str_eq_prefix(name, "pillarix_shell")) return 1;
    if (str_contains(name, "qpa") || str_contains(name, "qtest")) return 1;
    return 0;
}

static void kthread_exit_trampoline(void) {
    sched_exit_current(0);
    while (1) { __asm__ volatile("hlt"); }
}

/* очереди */

static void rq_enqueue_locked(per_cpu_rq_t* rq, int tid) {
    if (tid < 0 || tid >= MAX_TASKS) return;
    task_t* t = &tasks[tid];
    if (t->in_rq) return;

    t->rq_prev = rq->tail;
    t->rq_next = -1;
    if (rq->tail >= 0) {
        tasks[rq->tail].rq_next = tid;
    } else {
        rq->head = tid;
    }
    rq->tail = tid;
    t->in_rq = 1;
    rq->count++;
    rq->weighted_load += t->weight ? t->weight : 1024ULL;
}

static void rq_dequeue_locked(per_cpu_rq_t* rq, int tid) {
    if (tid < 0 || tid >= MAX_TASKS) return;
    task_t* t = &tasks[tid];
    if (!t->in_rq) return;

    if (t->rq_prev >= 0) {
        tasks[t->rq_prev].rq_next = t->rq_next;
    } else {
        rq->head = t->rq_next;
    }
    if (t->rq_next >= 0) {
        tasks[t->rq_next].rq_prev = t->rq_prev;
    } else {
        rq->tail = t->rq_prev;
    }
    t->rq_prev = -1;
    t->rq_next = -1;
    t->in_rq = 0;
    if (rq->count > 0) rq->count--;
    uint64_t w = t->weight ? t->weight : 1024ULL;
    rq->weighted_load = (rq->weighted_load >= w) ? (rq->weighted_load - w) : 0;
}

static void enqueue_task_on_cpu(int cpu_id, int tid) {
    if (cpu_id < 0 || cpu_id >= MAX_CPUS) return;
    per_cpu_rq_t* rq = &runqueues[cpu_id];
    ticket_lock(&rq->lock);
    rq_enqueue_locked(rq, tid);
    ticket_unlock(&rq->lock);
}

static void dequeue_task_from_cpu(int cpu_id, int tid) {
    if (cpu_id < 0 || cpu_id >= MAX_CPUS) return;
    per_cpu_rq_t* rq = &runqueues[cpu_id];
    ticket_lock(&rq->lock);
    rq_dequeue_locked(rq, tid);
    ticket_unlock(&rq->lock);
}

/* вызывать под task_table_lock */
static void make_task_runnable_locked(int tid, uint32_t boost) {
    if (tid < 0 || tid >= MAX_TASKS) return;
    task_t* t = &tasks[tid];
    int cpu = t->cpu_id;
    if (cpu < 0 || cpu >= MAX_CPUS) cpu = 0;
    if (t->sleep_until_tick != 0) {
        t->sleep_until_tick = 0;
        if (sleeping_count > 0) __sync_sub_and_fetch(&sleeping_count, 1);
    }
    t->state = TASK_RUNNABLE;
    if (boost > 0) t->boost_ticks = boost;
    per_cpu_rq_t* rq = &runqueues[cpu];
    ticket_lock(&rq->lock);
    rq_enqueue_locked(rq, tid);
    ticket_unlock(&rq->lock);
}

/* wait queues */

void wq_init(wait_queue_t* wq) {
    if (!wq) return;
    ticket_lock_init(&wq->lock);
    wq->count = 0;
}

void wq_add(wait_queue_t* wq, int tid) {
    if (!wq || tid < 0 || tid >= MAX_TASKS) return;
    uint64_t flags = ticket_lock_irqsave(&wq->lock);
    for (int i = 0; i < wq->count; i++) {
        if (wq->tids[i] == tid) {
            ticket_unlock_irqrestore(&wq->lock, flags);
            return;
        }
    }
    if (wq->count < MAX_TASKS) {
        wq->tids[wq->count++] = tid;
    }
    ticket_unlock_irqrestore(&wq->lock, flags);
}

void wq_remove(wait_queue_t* wq, int tid) {
    if (!wq || tid < 0 || tid >= MAX_TASKS) return;
    uint64_t flags = ticket_lock_irqsave(&wq->lock);
    for (int i = 0; i < wq->count; i++) {
        if (wq->tids[i] == tid) {
            wq->tids[i] = wq->tids[--wq->count];
            break;
        }
    }
    ticket_unlock_irqrestore(&wq->lock, flags);
}

int wq_wake_one(wait_queue_t* wq) {
    if (!wq) return 0;
    int tid = -1;
    uint64_t flags = ticket_lock_irqsave(&wq->lock);
    if (wq->count > 0) {
        tid = wq->tids[0];
        wq->tids[0] = wq->tids[--wq->count];
    }
    ticket_unlock_irqrestore(&wq->lock, flags);
    /* будим без wq->lock */
    if (tid >= 0) {
        return sched_wake_task(tid);
    }
    return 0;
}

int wq_wake_all(wait_queue_t* wq) {
    if (!wq) return 0;
    int batch[MAX_TASKS];
    int n = 0;
    uint64_t flags = ticket_lock_irqsave(&wq->lock);
    n = wq->count;
    for (int i = 0; i < n; i++) {
        batch[i] = wq->tids[i];
    }
    wq->count = 0;
    ticket_unlock_irqrestore(&wq->lock, flags);
    /* будим без wq->lock */
    int woken = 0;
    for (int i = 0; i < n; i++) {
        if (sched_wake_task(batch[i])) woken++;
    }
    return woken;
}

/* рипер */

/* вызывать под task_table_lock */
static void wake_reaper_locked(void) {
    reap_pending = 1;
    if (reaper_tid >= 0 && reaper_tid < MAX_TASKS) {
        if (tasks[reaper_tid].state == TASK_BLOCKED) {
            make_task_runnable_locked(reaper_tid, 4);
        } else if (tasks[reaper_tid].state == TASK_RUNNABLE) {
            tasks[reaper_tid].wake_pending = 1;
        }
    }
}

static void kthread_reaper_main(uint64_t arg) {
    (void)arg;
    while (1) {
        if (sched_reap_dead_tasks()) {
            sched_yield();
            continue;
        }
        sched_prepare_block_current();
        if (!reap_pending) {
            sched_block_current();
        } else {
            sched_yield();
        }
    }
}

void init_scheduler(void) {
    uint64_t flags = ticket_lock_irqsave(&task_table_lock);
    kernel_cr3 = read_cr3_reg();
    for (int i = 0; i < MAX_TASKS; i++) {
        tasks[i].id = i;
        tasks[i].tgid = i;
        tasks[i].wake_pending = 0;
        tasks[i].on_cpu = 0;
        tasks[i].needs_reap = 0;
        tasks[i].zombie_after_reap = 0;
        tasks[i].in_rq = 0;
        tasks[i].rq_prev = -1;
        tasks[i].rq_next = -1;
        tasks[i].state = TASK_FREE;
        tasks[i].kstack_top = (uint64_t)(task_kstacks[i] + TASK_KSTACK_SIZE);
        tasks[i].user_heap_start = 0;
        tasks[i].user_heap_end = 0;
        tasks[i].fs_base = 0;
        tasks[i].cr3 = kernel_cr3;
        tasks[i].sleep_until_tick = 0;
        tasks[i].exe_path[0] = '\0';
        tasks[i].vruntime = 0;
        tasks[i].weight = 1024;
        tasks[i].slice_left = 3;
        tasks[i].base_slice = 3;
        tasks[i].boost_ticks = 0;
        tasks[i].prio = PRIO_NORMAL;
    }
    for (int c = 0; c < MAX_CPUS; c++) {
        ticket_lock_init(&runqueues[c].lock);
        runqueues[c].head = -1;
        runqueues[c].tail = -1;
        runqueues[c].count = 0;
        runqueues[c].cur_tid = -1;
        runqueues[c].need_resched = 0;
        runqueues[c].idle_rsp = 0;
        runqueues[c].ticks = 0;
        runqueues[c].min_vruntime = 0;
        runqueues[c].weighted_load = 0;
    }
    wq_init(&exit_waitq);
    reaper_tid = -1;
    reap_pending = 0;
    sleeping_count = 0;
    sched_ready = 1;
    ticket_unlock_irqrestore(&task_table_lock, flags);

    int rtid = sched_spawn_kthread("reaper", kthread_reaper_main, 0);
    if (rtid >= 0 && rtid < MAX_TASKS) {
        flags = ticket_lock_irqsave(&task_table_lock);
        reaper_tid = rtid;
        ticket_unlock_irqrestore(&task_table_lock, flags);
    }
}

static int pick_least_loaded_cpu(void) {
    int ncpus = smp_cpu_count();
    if (ncpus < 1) ncpus = 1;
    if (ncpus > MAX_CPUS) ncpus = MAX_CPUS;

    int best_cpu = 0;
    uint64_t best_load = __atomic_load_n(&runqueues[0].weighted_load, __ATOMIC_RELAXED);

    for (int c = 1; c < ncpus; c++) {
        if (!smp_is_cpu_online(c)) continue;
        uint64_t load = __atomic_load_n(&runqueues[c].weighted_load, __ATOMIC_RELAXED);
        if (load < best_load) {
            best_load = load;
            best_cpu = c;
        }
    }
    return best_cpu;
}

static int steal_task_for_cpu_locked(int target_cpu, per_cpu_rq_t* target_rq) {
    int ncpus = smp_cpu_count();
    if (ncpus <= 1) return -1;
    if (ncpus > MAX_CPUS) ncpus = MAX_CPUS;

    int busiest_cpu = -1;
    int max_cnt = 1;
    for (int c = 0; c < ncpus; c++) {
        if (c == target_cpu || !smp_is_cpu_online(c)) continue;
        int cnt = __atomic_load_n(&runqueues[c].count, __ATOMIC_RELAXED);
        if (cnt > max_cnt) {
            max_cnt = cnt;
            busiest_cpu = c;
        }
    }
    if (busiest_cpu < 0) return -1;

    per_cpu_rq_t* src_rq = &runqueues[busiest_cpu];
    /* Соблюдаем Lock Ordering (task_table_lock -> runqueue_lock) через неблокирующий trylock,
     * чтобы изменение tasks[tid].cpu_id не гонялось с sched_exit_group / sched_reap_dead_tasks. */
    if (!ticket_trylock(&task_table_lock)) return -1;
    if (!ticket_trylock(&src_rq->lock)) {
        ticket_unlock(&task_table_lock);
        return -1;
    }

    int stolen = -1;
    int cur_on_busiest = src_rq->cur_tid;
    int tid = src_rq->head;
    while (tid >= 0 && tid < MAX_TASKS) {
        int next = tasks[tid].rq_next;
        if (tasks[tid].state == TASK_RUNNABLE && !tasks[tid].needs_reap &&
            tid != cur_on_busiest && !tasks[tid].on_cpu) {
            rq_dequeue_locked(src_rq, tid);
            tasks[tid].cpu_id = target_cpu;
            tasks[tid].vruntime = target_rq->min_vruntime;
            rq_enqueue_locked(target_rq, tid);
            stolen = tid;
            break;
        }
        tid = next;
    }

    ticket_unlock(&src_rq->lock);
    ticket_unlock(&task_table_lock);
    return stolen;
}

static int pick_next_eevdf_locked(per_cpu_rq_t* rq) {
    int best_tid = -1;
    uint64_t best_score = (uint64_t)-1;
    uint64_t min_vr = (uint64_t)-1;
    int cur_on_cpu = rq->cur_tid;

    int tid = rq->head;
    while (tid >= 0) {
        int next = tasks[tid].rq_next;
        if (tasks[tid].state != TASK_RUNNABLE) {
            rq_dequeue_locked(rq, tid);
            tid = next;
            continue;
        }
        if (tasks[tid].on_cpu && tid != cur_on_cpu) {
            tid = next;
            continue;
        }
        if (tasks[tid].vruntime < min_vr) min_vr = tasks[tid].vruntime;

        uint64_t eff_vr = tasks[tid].vruntime;
        if (tasks[tid].boost_ticks > 0) {
            eff_vr = (eff_vr > 4096) ? (eff_vr - 4096) : 0;
        }
        if (eff_vr < best_score) {
            best_score = eff_vr;
            best_tid = tid;
        }
        tid = next;
    }

    if (min_vr != (uint64_t)-1) {
        rq->min_vruntime = min_vr;
    }
    return best_tid;
}

static void wakeup_expired_sleepers(void) {
    if (__atomic_load_n(&sleeping_count, __ATOMIC_RELAXED) <= 0) return;

    uint64_t total_t = sched_get_total_ticks();
    uint64_t tflags = ticket_lock_irqsave(&task_table_lock);
    for (int i = 0; i < MAX_TASKS; i++) {
        if (tasks[i].state == TASK_BLOCKED && tasks[i].sleep_until_tick != 0 &&
            total_t >= tasks[i].sleep_until_tick) {
            make_task_runnable_locked(i, 3);
        }
    }
    ticket_unlock_irqrestore(&task_table_lock, tflags);
}

/* 0 yield, 1 тик, 2 ipi */
static uint64_t sched_switch_internal(uint64_t current_rsp, int mode) {
    if (!sched_ready) return current_rsp;

    int cpu = smp_current_cpu();
    if (cpu < 0 || cpu >= MAX_CPUS) return current_rsp;
    int is_timer_tick = (mode == 1);

    /* сначала разбудить спящих, потом брать rq->lock */
    if (is_timer_tick && cpu == 0) {
        __atomic_fetch_add(&runqueues[cpu].ticks, 1, __ATOMIC_RELAXED);
        wakeup_expired_sleepers();
    } else if (is_timer_tick) {
        __atomic_fetch_add(&runqueues[cpu].ticks, 1, __ATOMIC_RELAXED);
    }

    per_cpu_rq_t* rq = &runqueues[cpu];
    uint64_t flags = ticket_lock_irqsave(&rq->lock);

    int cur_tid = rq->cur_tid;
    int need_wake_reaper = 0;
    if (cur_tid >= 0 && cur_tid < MAX_TASKS) {
        task_t* cur = &tasks[cur_tid];
        cur->rsp = current_rsp;

        if (is_timer_tick && cur->state == TASK_RUNNABLE) {
            cur->ticks_used++;
            uint64_t delta = (1024ULL * 1024ULL) / (cur->weight ? cur->weight : 1024ULL);
            cur->vruntime += delta;
            if (cur->boost_ticks > 0) cur->boost_ticks--;

            int resched = __atomic_exchange_n(&rq->need_resched, 0, __ATOMIC_ACQUIRE);
            int head_boosted = (rq->head >= 0 && rq->head < MAX_TASKS &&
                                rq->head != cur_tid &&
                                tasks[rq->head].state == TASK_RUNNABLE &&
                                tasks[rq->head].boost_ticks > 0);
            if (!resched && !head_boosted && cur->slice_left > 1) {
                cur->slice_left--;
                ticket_unlock_irqrestore(&rq->lock, flags);
                return current_rsp;
            }
            cur->slice_left = cur->base_slice;
        } else if (mode == 0 && cur->state == TASK_RUNNABLE) {
            cur->boost_ticks = 3;
            cur->slice_left = cur->base_slice;
            __atomic_store_n(&rq->need_resched, 0, __ATOMIC_RELEASE);
        } else {
            __atomic_store_n(&rq->need_resched, 0, __ATOMIC_RELEASE);
        }
    } else {
        rq->idle_rsp = current_rsp;
        __atomic_store_n(&rq->need_resched, 0, __ATOMIC_RELEASE);
    }

    int next_tid = pick_next_eevdf_locked(rq);
    if (next_tid < 0) {
        next_tid = steal_task_for_cpu_locked(cpu, rq);
    }

    if (cpu == 0 && cur_tid >= 0 && !is_timer_tick && rq->idle_rsp != 0 && next_tid == cur_tid) {
        tasks[cur_tid].on_cpu = 0;
        if (tasks[cur_tid].state == TASK_DYING && tasks[cur_tid].needs_reap) {
            need_wake_reaper = 1;
        }
        rq->cur_tid = -1;
        gdt_set_tss_rsp0(cpu, gdt_get_cpu_stack_top(cpu));
        gdt_set_fs_base(0);
        switch_cr3_if_needed(kernel_cr3);
        uint64_t ret = rq->idle_rsp;
        ticket_unlock_irqrestore(&rq->lock, flags);
        if (need_wake_reaper) {
            uint64_t tf = ticket_lock_irqsave(&task_table_lock);
            wake_reaper_locked();
            ticket_unlock_irqrestore(&task_table_lock, tf);
        }
        return ret;
    }

    if (next_tid >= 0) {
        if (cur_tid >= 0 && cur_tid != next_tid) {
            tasks[cur_tid].on_cpu = 0;
            if (tasks[cur_tid].state == TASK_DYING && tasks[cur_tid].needs_reap) {
                need_wake_reaper = 1;
            }
        }
        tasks[next_tid].on_cpu = 1;
        rq->cur_tid = next_tid;
        if (tasks[next_tid].slice_left == 0) tasks[next_tid].slice_left = tasks[next_tid].base_slice;
        gdt_set_tss_rsp0(cpu, tasks[next_tid].kstack_top);
        gdt_set_fs_base(tasks[next_tid].fs_base);
        switch_cr3_if_needed(tasks[next_tid].cr3 ? tasks[next_tid].cr3 : kernel_cr3);
        uint64_t ret = tasks[next_tid].rsp;
        ticket_unlock_irqrestore(&rq->lock, flags);
        if (need_wake_reaper) {
            uint64_t tf = ticket_lock_irqsave(&task_table_lock);
            wake_reaper_locked();
            ticket_unlock_irqrestore(&task_table_lock, tf);
        }
        return ret;
    }

    if (cur_tid >= 0 && rq->idle_rsp != 0) {
        tasks[cur_tid].on_cpu = 0;
        if (tasks[cur_tid].state == TASK_DYING && tasks[cur_tid].needs_reap) {
            need_wake_reaper = 1;
        }
        rq->cur_tid = -1;
        gdt_set_tss_rsp0(cpu, gdt_get_cpu_stack_top(cpu));
        gdt_set_fs_base(0);
        switch_cr3_if_needed(kernel_cr3);
        uint64_t ret = rq->idle_rsp;
        ticket_unlock_irqrestore(&rq->lock, flags);
        if (need_wake_reaper) {
            uint64_t tf = ticket_lock_irqsave(&task_table_lock);
            wake_reaper_locked();
            ticket_unlock_irqrestore(&task_table_lock, tf);
        }
        return ret;
    }

    ticket_unlock_irqrestore(&rq->lock, flags);
    return current_rsp;
}

uint64_t sched_tick(uint64_t current_rsp) {
    return sched_switch_internal(current_rsp, 1);
}

uint64_t sched_yield_c(uint64_t current_rsp) {
    return sched_switch_internal(current_rsp, 0);
}

uint64_t sched_resched_ipi(uint64_t current_rsp) {
    return sched_switch_internal(current_rsp, 2);
}

void sched_yield(void) {
    __asm__ volatile("int $0x81");
}

/* собираем switch_frame_t из pt_regs_t родителя */
static uint64_t build_child_switch_frame(uint64_t ktop, const pt_regs_t* pregs, uint64_t child_rsp) {
    switch_frame_t* sf = (switch_frame_t*)(ktop - sizeof(switch_frame_t));
    sf->ss     = USER_DS;
    sf->rsp    = (child_rsp != 0) ? child_rsp : pregs->rsp;
    sf->rflags = pregs->rflags | 0x200ULL;
    sf->cs     = USER_CS;
    sf->rip    = pregs->rip;

    sf->rax    = 0;
    sf->rbx    = pregs->rbx;
    sf->rcx    = pregs->rip;
    sf->rdx    = pregs->rdx;
    sf->rsi    = pregs->rsi;
    sf->rdi    = pregs->rdi;
    sf->rbp    = pregs->rbp;
    sf->r8     = pregs->r8;
    sf->r9     = pregs->r9;     /* musl __clone суёт указатель на функцию сюда */
    sf->r10    = pregs->r10;
    sf->r11    = pregs->rflags;
    sf->r12    = pregs->r12;
    sf->r13    = pregs->r13;
    sf->r14    = pregs->r14;
    sf->r15    = pregs->r15;
    return (uint64_t)sf;
}

static int sched_create_task_internal(const char* name, int is_user,
                                      uint64_t entry, uint64_t arg_or_rsp,
                                      uint64_t mem_base, uint64_t mem_size) {
    uint64_t flags = ticket_lock_irqsave(&task_table_lock);

    int tid = -1;
    for (int i = 0; i < MAX_TASKS; i++) {
        if (tasks[i].state == TASK_FREE) {
            tid = i;
            break;
        }
    }
    if (tid < 0) {
        ticket_unlock_irqrestore(&task_table_lock, flags);
        return -1;
    }

    int target_cpu = pick_least_loaded_cpu();
    task_t* t = &tasks[tid];
    t->id = tid;
    t->tgid = tid;
    t->wake_pending = 0;
    t->on_cpu = 0;
    t->needs_reap = 0;
    t->zombie_after_reap = 0;
    t->in_rq = 0;
    t->rq_prev = -1;
    t->rq_next = -1;
    t->cpu_id = target_cpu;
    t->is_user = is_user;
    t->user_mem_base = mem_base;
    t->user_mem_size = mem_size;
    t->user_heap_start = 0;
    t->user_heap_end = 0;
    t->fs_base = 0;
    t->cr3 = kernel_cr3;
    t->sleep_until_tick = 0;
    t->exe_path[0] = '\0';
    t->exit_code = 0;
    t->ticks_used = 0;
    copy_name(t->name, name);

    if (is_interactive_name(name)) {
        t->prio = PRIO_INTERACTIVE;
        t->weight = 2048;
        t->base_slice = 12; /* ~12мс @ 1кГц */
        t->boost_ticks = 8;
    } else {
        t->prio = PRIO_NORMAL;
        t->weight = 1024;
        t->base_slice = 10; /* ~10мс @ 1кГц */
        t->boost_ticks = 4;
    }
    t->slice_left = t->base_slice;
    t->vruntime = runqueues[target_cpu].min_vruntime;

    uint64_t ktop = (uint64_t)(task_kstacks[tid] + TASK_KSTACK_SIZE);
    t->kstack_top = ktop;

    uint64_t target_rsp = arg_or_rsp;
    uint64_t frame_top = ktop;
    if (!is_user) {
        uint64_t* tramp = (uint64_t*)ktop;
        *(--tramp) = (uint64_t)kthread_exit_trampoline;
        target_rsp = (uint64_t)tramp;
        frame_top = ktop - 16;
    }

    switch_frame_t* sf = (switch_frame_t*)(frame_top - sizeof(switch_frame_t));
    sf->ss     = is_user ? USER_DS : KERNEL_DS;
    sf->rsp    = target_rsp;
    sf->rflags = 0x202ULL;
    sf->cs     = is_user ? USER_CS : KERNEL_CS;
    sf->rip    = entry;
    sf->rax    = 0;
    sf->rbx    = 0;
    sf->rcx    = is_user ? 0 : arg_or_rsp;
    sf->rdx    = 0;
    sf->rsi    = 0;
    sf->rdi    = 0;
    sf->rbp    = 0;
    sf->r8     = 0;
    sf->r9     = 0;
    sf->r10    = 0;
    sf->r11    = 0;
    sf->r12    = 0;
    sf->r13    = 0;
    sf->r14    = 0;
    sf->r15    = 0;

    t->rsp = (uint64_t)sf;
    make_task_runnable_locked(tid, t->boost_ticks);

    ticket_unlock_irqrestore(&task_table_lock, flags);
    return tid;
}

int sched_spawn_kthread(const char* name, void (*entry)(uint64_t arg), uint64_t arg) {
    return sched_create_task_internal(name, 0, (uint64_t)entry, arg, 0, 0);
}

int sched_spawn_user(const char* name, uint64_t entry, uint64_t user_rsp,
                     uint64_t mem_base, uint64_t mem_size) {
    return sched_create_task_internal(name, 1, entry, user_rsp, mem_base, mem_size);
}

/*
 * Клонирование пользовательского потока (CLONE_VM | CLONE_THREAD | CLONE_SETTLS).
 * Использует типизированный pt_regs_t вместо магических смещений на стеке родителя.
 */
int sched_clone_user_thread(uint64_t child_rsp, uint64_t tls_base, int has_tls) {
    int cpu = smp_current_cpu();
    if (cpu < 0 || cpu >= MAX_CPUS) return -1;

    uint64_t flags = ticket_lock_irqsave(&task_table_lock);
    int ptid = runqueues[cpu].cur_tid;
    if (ptid < 0 || ptid >= MAX_TASKS || !tasks[ptid].is_user ||
        tasks[ptid].state == TASK_DYING) {
        ticket_unlock_irqrestore(&task_table_lock, flags);
        return -1;
    }

    int ctid = -1;
    for (int i = 0; i < MAX_TASKS; i++) {
        if (tasks[i].state == TASK_FREE) {
            ctid = i;
            break;
        }
    }
    if (ctid < 0) {
        ticket_unlock_irqrestore(&task_table_lock, flags);
        return -1;
    }

    task_t* parent = &tasks[ptid];
    const pt_regs_t* pregs = pt_regs_from_kstack_top(parent->kstack_top);
    int target_cpu = pick_least_loaded_cpu();

    task_t* t = &tasks[ctid];
    t->id = ctid;
    t->tgid = parent->tgid;
    t->wake_pending = 0;
    t->on_cpu = 0;
    t->needs_reap = 0;
    t->zombie_after_reap = 0;
    t->in_rq = 0;
    t->rq_prev = -1;
    t->rq_next = -1;
    t->cpu_id = target_cpu;
    t->is_user = 1;
    t->user_mem_base = parent->user_mem_base;
    t->user_mem_size = parent->user_mem_size;
    t->user_heap_start = parent->user_heap_start;
    t->user_heap_end = parent->user_heap_end;
    t->fs_base = has_tls ? tls_base : parent->fs_base;
    t->cr3 = parent->cr3;
    t->sleep_until_tick = 0;
    t->exit_code = 0;
    t->ticks_used = 0;
    copy_name(t->name, parent->name);

    t->prio = parent->prio;
    t->weight = parent->weight;
    t->base_slice = parent->base_slice;
    t->slice_left = t->base_slice;
    t->boost_ticks = 3;
    t->vruntime = runqueues[target_cpu].min_vruntime;

    uint64_t ktop = (uint64_t)(task_kstacks[ctid] + TASK_KSTACK_SIZE);
    t->kstack_top = ktop;
    t->rsp = build_child_switch_frame(ktop, pregs, child_rsp);
    make_task_runnable_locked(ctid, 3);

    ticket_unlock_irqrestore(&task_table_lock, flags);
    return ctid;
}

static int group_has_active_or_dying_sibling_locked(int leader_tid, int tgid) {
    for (int j = 0; j < MAX_TASKS; j++) {
        if (j == leader_tid) continue;
        if (tasks[j].tgid == tgid &&
            (tasks[j].state == TASK_RUNNABLE || tasks[j].state == TASK_BLOCKED ||
             tasks[j].state == TASK_DYING || tasks[j].needs_reap || tasks[j].on_cpu)) {
            return 1;
        }
    }
    return 0;
}

/*
 * Двухфазный reaper (выполняется вне task_table_lock и не на стеке завершаемой задачи):
 *  - Фаза 1: очистка и освобождение не-лидерских потоков с on_cpu == 0.
 *  - Фаза 2: очистка лидера группы только после того, как все sibling-потоки
 *            покинули CPU (on_cpu == 0) и завершили собственный posix_cleanup_task.
 */
int sched_reap_dead_tasks(void) {
    int batch[MAX_TASKS];
    int cnt = 0;
    int reaped_any = 0;
    int still_pending = 0;
    int wake_waiters = 0;

    /* не лидеры */
    uint64_t flags = ticket_lock_irqsave(&task_table_lock);
    reap_pending = 0;
    for (int i = 0; i < MAX_TASKS; i++) {
        if (tasks[i].state != TASK_DYING) continue;
        if (!tasks[i].needs_reap || tasks[i].on_cpu) {
            still_pending = 1;
            continue;
        }
        if (tasks[i].tgid != i) {
            tasks[i].needs_reap = 0;
            dequeue_task_from_cpu(tasks[i].cpu_id, i);
            batch[cnt++] = i;
        } else {
            still_pending = 1;
        }
    }
    if (still_pending) reap_pending = 1;
    ticket_unlock_irqrestore(&task_table_lock, flags);

    if (cnt > 0) {
        for (int k = 0; k < cnt; k++) {
            posix_cleanup_task(batch[k]);
        }
        flags = ticket_lock_irqsave(&task_table_lock);
        for (int k = 0; k < cnt; k++) {
            int tid = batch[k];
            if (tasks[tid].state == TASK_DYING && !tasks[tid].on_cpu) {
                tasks[tid].wake_pending = 0;
                tasks[tid].sleep_until_tick = 0;
                tasks[tid].needs_reap = 0;
                tasks[tid].zombie_after_reap = 0;
                tasks[tid].state = TASK_FREE;
                reaped_any = 1;
                wake_waiters = 1;
            }
        }
        ticket_unlock_irqrestore(&task_table_lock, flags);
    }

    /* лидеры */
    cnt = 0;
    still_pending = 0;
    flags = ticket_lock_irqsave(&task_table_lock);
    for (int i = 0; i < MAX_TASKS; i++) {
        if (tasks[i].state != TASK_DYING) continue;
        if (!tasks[i].needs_reap || tasks[i].on_cpu) {
            still_pending = 1;
            continue;
        }
        if (tasks[i].tgid == i) {
            if (group_has_active_or_dying_sibling_locked(i, tasks[i].tgid)) {
                still_pending = 1;
                continue;
            }
            tasks[i].needs_reap = 0;
            tasks[i].cr3 = kernel_cr3;
            dequeue_task_from_cpu(tasks[i].cpu_id, i);
            batch[cnt++] = i;
        } else {
            still_pending = 1;
        }
    }
    if (still_pending) reap_pending = 1;
    ticket_unlock_irqrestore(&task_table_lock, flags);

    if (cnt > 0) {
        for (int k = 0; k < cnt; k++) {
            posix_cleanup_task(batch[k]);
            exec_release_task_slot(batch[k]);
        }
        flags = ticket_lock_irqsave(&task_table_lock);
        for (int k = 0; k < cnt; k++) {
            int tid = batch[k];
            if (tasks[tid].state == TASK_DYING && !tasks[tid].on_cpu) {
                tasks[tid].wake_pending = 0;
                tasks[tid].sleep_until_tick = 0;
                tasks[tid].needs_reap = 0;
                int become_zombie = tasks[tid].zombie_after_reap;
                tasks[tid].zombie_after_reap = 0;
                tasks[tid].state = become_zombie ? TASK_ZOMBIE : TASK_FREE;
                reaped_any = 1;
                wake_waiters = 1;
            }
        }
        ticket_unlock_irqrestore(&task_table_lock, flags);
    }

    if (wake_waiters) {
        wq_wake_all(&exit_waitq);
    }

    return reaped_any;
}

uint64_t sched_wait(int task_id) {
    if (task_id < 0 || task_id >= MAX_TASKS) return (uint64_t)-1;
    int self_tid = sched_current_tid();

    while (1) {
        wq_add(&exit_waitq, self_tid);
        sched_prepare_block_current();
        sched_reap_dead_tasks();

        uint64_t flags = ticket_lock_irqsave(&task_table_lock);
        if (tasks[task_id].state == TASK_ZOMBIE && !tasks[task_id].on_cpu && !tasks[task_id].needs_reap) {
            uint64_t code = tasks[task_id].exit_code;
            tasks[task_id].state = TASK_FREE;
            ticket_unlock_irqrestore(&task_table_lock, flags);
            wq_remove(&exit_waitq, self_tid);
            return code;
        }
        if (tasks[task_id].state == TASK_FREE) {
            ticket_unlock_irqrestore(&task_table_lock, flags);
            wq_remove(&exit_waitq, self_tid);
            return 0;
        }
        ticket_unlock_irqrestore(&task_table_lock, flags);

        sched_block_current();
    }
}

void sched_exit_current(uint64_t code) {
    int cpu = smp_current_cpu();
    uint64_t flags = ticket_lock_irqsave(&task_table_lock);
    int tid = (cpu >= 0 && cpu < MAX_CPUS) ? runqueues[cpu].cur_tid : -1;
    if (tid >= 0 && tid < MAX_TASKS && tid != reaper_tid) {
        if (tasks[tid].state != TASK_DYING && tasks[tid].state != TASK_ZOMBIE) {
            tasks[tid].exit_code = code;
            if (tasks[tid].sleep_until_tick != 0) {
                tasks[tid].sleep_until_tick = 0;
                if (sleeping_count > 0) __sync_sub_and_fetch(&sleeping_count, 1);
            }
            tasks[tid].wake_pending = 0;
            tasks[tid].zombie_after_reap = (tasks[tid].tgid == tid) ? 1 : 0;
            tasks[tid].needs_reap = 1;
            tasks[tid].state = TASK_DYING;
            dequeue_task_from_cpu(tasks[tid].cpu_id, tid);
            wake_reaper_locked();
        }
    }
    ticket_unlock_irqrestore(&task_table_lock, flags);

    while (1) {
        sched_yield();
        __asm__ volatile("sti; hlt");
    }
}

void sched_exit_group(uint64_t code) {
    int cpu = smp_current_cpu();
    uint64_t flags = ticket_lock_irqsave(&task_table_lock);
    int cur = (cpu >= 0 && cpu < MAX_CPUS) ? runqueues[cpu].cur_tid : -1;
    if (cur < 0 || cur >= MAX_TASKS || cur == reaper_tid) {
        ticket_unlock_irqrestore(&task_table_lock, flags);
        return;
    }
    int my_tgid = tasks[cur].tgid;

    for (int i = 0; i < MAX_TASKS; i++) {
        if (i == reaper_tid) continue;
        if (tasks[i].state != TASK_FREE && tasks[i].tgid == my_tgid) {
            if (tasks[i].state != TASK_DYING && tasks[i].state != TASK_ZOMBIE) {
                tasks[i].exit_code = code;
                if (tasks[i].sleep_until_tick != 0) {
                    tasks[i].sleep_until_tick = 0;
                    if (sleeping_count > 0) __sync_sub_and_fetch(&sleeping_count, 1);
                }
                tasks[i].wake_pending = 0;
                tasks[i].zombie_after_reap = (i == my_tgid) ? 1 : 0;
                tasks[i].needs_reap = 1;
                tasks[i].state = TASK_DYING;
                dequeue_task_from_cpu(tasks[i].cpu_id, i);
            }
        }
    }
    wake_reaper_locked();
    ticket_unlock_irqrestore(&task_table_lock, flags);

    while (1) {
        sched_yield();
        __asm__ volatile("sti; hlt");
    }
}

void sched_prepare_block_current(void) {
    int cpu = smp_current_cpu();
    if (cpu < 0 || cpu >= MAX_CPUS) return;
    uint64_t flags = ticket_lock_irqsave(&task_table_lock);
    int tid = runqueues[cpu].cur_tid;
    if (tid >= 0 && tid < MAX_TASKS) {
        tasks[tid].wake_pending = 0;
        if (tasks[tid].sleep_until_tick != 0) {
            tasks[tid].sleep_until_tick = 0;
            if (sleeping_count > 0) __sync_sub_and_fetch(&sleeping_count, 1);
        }
    }
    ticket_unlock_irqrestore(&task_table_lock, flags);
}

void sched_block_current_until(uint64_t wake_tick) {
    int cpu = smp_current_cpu();
    if (cpu < 0 || cpu >= MAX_CPUS) return;
    uint64_t flags = ticket_lock_irqsave(&task_table_lock);
    int tid = runqueues[cpu].cur_tid;
    if (tid >= 0 && tid < MAX_TASKS) {
        if (tasks[tid].wake_pending) {
            tasks[tid].wake_pending = 0;
            if (tasks[tid].sleep_until_tick != 0) {
                tasks[tid].sleep_until_tick = 0;
                if (sleeping_count > 0) __sync_sub_and_fetch(&sleeping_count, 1);
            }
            ticket_unlock_irqrestore(&task_table_lock, flags);
            return;
        }
        if (wake_tick != 0 && tasks[tid].sleep_until_tick == 0) {
            __sync_add_and_fetch(&sleeping_count, 1);
        } else if (wake_tick == 0 && tasks[tid].sleep_until_tick != 0) {
            if (sleeping_count > 0) __sync_sub_and_fetch(&sleeping_count, 1);
        }
        tasks[tid].sleep_until_tick = wake_tick;
        tasks[tid].state = TASK_BLOCKED;
        dequeue_task_from_cpu(tasks[tid].cpu_id, tid);
    }
    ticket_unlock_irqrestore(&task_table_lock, flags);
    sched_yield();
}

void sched_block_current(void) {
    sched_block_current_until(0);
}

int sched_wake_task(int tid) {
    if (tid < 0 || tid >= MAX_TASKS) return 0;
    uint64_t flags = ticket_lock_irqsave(&task_table_lock);
    int woken = 0;
    int ipi_cpu = -1;
    if (tasks[tid].state == TASK_BLOCKED) {
        make_task_runnable_locked(tid, 4);
        woken = 1;
        int cpu = tasks[tid].cpu_id;
        if (cpu >= 0 && cpu < MAX_CPUS) {
            int cur_on = runqueues[cpu].cur_tid;
            int higher_prio = (cur_on < 0 || cur_on >= MAX_TASKS ||
                               tasks[tid].prio < tasks[cur_on].prio);
            if (tasks[tid].boost_ticks > 0 || higher_prio) {
                __atomic_store_n(&runqueues[cpu].need_resched, 1, __ATOMIC_RELEASE);
                if (cpu != smp_current_cpu() && smp_is_cpu_online(cpu)) {
                    ipi_cpu = cpu;
                }
            }
        }
    } else if (tasks[tid].state == TASK_RUNNABLE) {
        tasks[tid].wake_pending = 1;
        woken = 1;
    }
    ticket_unlock_irqrestore(&task_table_lock, flags);
    if (ipi_cpu >= 0) {
        lapic_send_fixed_ipi(acpi_get_apic_id(ipi_cpu), IPI_RESCHED_VECTOR);
    }
    return woken;
}

int sched_set_task_prio(int tid, int prio) {
    if (tid < 0) tid = sched_current_tid();
    if (tid < 0 || tid >= MAX_TASKS) return -22;
    if (prio < PRIO_INTERACTIVE || prio > PRIO_BATCH) return -22;

    uint64_t flags = ticket_lock_irqsave(&task_table_lock);
    if (tasks[tid].state == TASK_FREE) {
        ticket_unlock_irqrestore(&task_table_lock, flags);
        return -3;
    }
    task_t* t = &tasks[tid];
    t->prio = (uint8_t)prio;
    if (prio == PRIO_INTERACTIVE) {
        t->weight = 2048;
        t->base_slice = 4;
        if (t->boost_ticks < 4) t->boost_ticks = 4;
    } else if (prio == PRIO_NORMAL) {
        t->weight = 1024;
        t->base_slice = 3;
    } else {
        t->weight = 512;
        t->base_slice = 2;
    }
    if (t->slice_left > t->base_slice) t->slice_left = t->base_slice;
    ticket_unlock_irqrestore(&task_table_lock, flags);
    return 0;
}

int sched_current_user_bounds(uint64_t* base_out, uint64_t* size_out) {
    int cpu = smp_current_cpu();
    if (cpu < 0 || cpu >= MAX_CPUS) return 0;
    int tid = runqueues[cpu].cur_tid;
    if (tid < 0 || tid >= MAX_TASKS) return 0;
    if (!tasks[tid].is_user) return 0;
    *base_out = tasks[tid].user_mem_base;
    *size_out = tasks[tid].user_mem_size;
    return 1;
}

void sched_set_user_heap(int tid, uint64_t heap_start, uint64_t heap_end) {
    if (tid < 0 || tid >= MAX_TASKS) return;
    uint64_t flags = ticket_lock_irqsave(&task_table_lock);
    tasks[tid].user_heap_start = heap_start;
    tasks[tid].user_heap_end = heap_end;
    ticket_unlock_irqrestore(&task_table_lock, flags);
}

int sched_current_heap_bounds(uint64_t* start_out, uint64_t* end_out) {
    int cpu = smp_current_cpu();
    if (cpu < 0 || cpu >= MAX_CPUS) return 0;
    int tid = runqueues[cpu].cur_tid;
    if (tid < 0 || tid >= MAX_TASKS) return 0;
    if (!tasks[tid].is_user || tasks[tid].user_heap_end <= tasks[tid].user_heap_start) return 0;
    *start_out = tasks[tid].user_heap_start;
    *end_out = tasks[tid].user_heap_end;
    return 1;
}

uint64_t sched_get_total_ticks(void) {
    uint64_t sum = 0;
    int n = smp_cpu_count();
    if (n > MAX_CPUS) n = MAX_CPUS;
    for (int i = 0; i < n; i++) {
        sum += __atomic_load_n(&runqueues[i].ticks, __ATOMIC_RELAXED);
    }
    return sum;
}

int sched_get_cpu_task_count(int cpu_id) {
    if (cpu_id < 0 || cpu_id >= MAX_CPUS) return 0;
    return __atomic_load_n(&runqueues[cpu_id].count, __ATOMIC_RELAXED);
}

uint64_t sched_get_cpu_ticks(int cpu_id) {
    if (cpu_id < 0 || cpu_id >= MAX_CPUS) return 0;
    return __atomic_load_n(&runqueues[cpu_id].ticks, __ATOMIC_RELAXED);
}

#define SNAPSHOT_BATCH_SIZE 8

/* без ядерных rsp/kstack_top */
static void fill_task_info_locked(task_info_t* dst, const task_t* src) {
    dst->id = src->id;
    dst->cpu_id = src->cpu_id;
    dst->is_user = src->is_user;
    dst->state = src->state;
    dst->rsp = 0;
    dst->kstack_top = 0;
    dst->user_mem_base = src->user_mem_base;
    dst->user_mem_size = src->user_mem_size;
    dst->exit_code = src->exit_code;
    dst->ticks_used = src->ticks_used;
    copy_name(dst->name, src->name);
}

int sched_snapshot_tasks(task_info_t* out, int max_items) {
    if (!out || max_items <= 0) return 0;
    if (max_items > MAX_TASKS) max_items = MAX_TASKS;

    uint64_t flags = ticket_lock_irqsave(&task_table_lock);
    int n = 0;
    for (int i = 0; i < MAX_TASKS && n < max_items; i++) {
        if (tasks[i].state != TASK_FREE) {
            fill_task_info_locked(&out[n], &tasks[i]);
            n++;
        }
    }
    ticket_unlock_irqrestore(&task_table_lock, flags);
    return n;
}

int sched_snapshot_tasks_user(uint64_t user_out, int max_items) {
    if (max_items <= 0) return 0;
    if (user_out == 0) return -14;
    if (max_items > MAX_TASKS) max_items = MAX_TASKS;

    uint64_t item_sz = (uint64_t)sizeof(task_info_t);
    if ((uint64_t)max_items > UINT64_MAX / item_sz) return -22;

    task_info_t batch[SNAPSHOT_BATCH_SIZE];
    int cursor = 0;
    int written = 0;

    while (cursor < MAX_TASKS && written < max_items) {
        int want = max_items - written;
        if (want > SNAPSHOT_BATCH_SIZE) want = SNAPSHOT_BATCH_SIZE;

        int batch_n = 0;
        uint64_t flags = ticket_lock_irqsave(&task_table_lock);
        while (cursor < MAX_TASKS && batch_n < want) {
            if (tasks[cursor].state != TASK_FREE) {
                fill_task_info_locked(&batch[batch_n], &tasks[cursor]);
                batch_n++;
            }
            cursor++;
        }
        ticket_unlock_irqrestore(&task_table_lock, flags);

        if (batch_n == 0) break;

        uint64_t byte_off = (uint64_t)written * item_sz;
        uint64_t byte_len = (uint64_t)batch_n * item_sz;
        if (byte_off > UINT64_MAX - user_out) return -14;

        int rc = copy_to_user_safe(user_out + byte_off, batch, byte_len);
        if (rc != 0) return rc;

        written += batch_n;
    }

    return written;
}

static void dbg_com_str(const char* s) {
    while (*s) {
        uint8_t b = (uint8_t)*s++;
        __asm__ volatile("outb %0, %1" :: "a"(b), "Nd"((uint16_t)0x3F8));
    }
}
static void dbg_com_hex(uint64_t v) {
    const char* h = "0123456789ABCDEF";
    dbg_com_str("0x");
    for (int sh = 60; sh >= 0; sh -= 4) {
        uint8_t d = (uint8_t)((v >> sh) & 0xF);
        __asm__ volatile("outb %0, %1" :: "a"((uint8_t)h[d]), "Nd"((uint16_t)0x3F8));
    }
}
extern int vm_demand_map_page(uint64_t target_cr3, uint64_t fault_va);
extern int vm_fork_prepare(int parent_tid, uint64_t* out_cr3, uint64_t* out_mem_base, uint64_t* out_mem_size, int* out_slot);
extern void vm_fork_abort(int slot, uint64_t cr3);
extern void exec_register_task_slot(int tid, int slot);

int sched_exc_dbg(uint64_t vec, uint64_t err, uint64_t rip, uint64_t cr2) {
    if (vec == 14 && (err & 0x04ULL) != 0 && cr2 >= 0x1000ULL) {
        int cpu = smp_current_cpu();
        int tid = (cpu >= 0 && cpu < MAX_CPUS) ? runqueues[cpu].cur_tid : -1;
        if (tid >= 0 && tid < MAX_TASKS && tasks[tid].is_user) {
            uint64_t hs = tasks[tid].user_heap_start;
            uint64_t he = tasks[tid].user_heap_end;
            if (he > hs && cr2 >= hs && cr2 < he) {
                if (vm_demand_map_page(tasks[tid].cr3, cr2)) {
                    return 1;
                }
            }
        }
    }
    int cpu = smp_current_cpu();
    int tid = (cpu >= 0 && cpu < MAX_CPUS) ? runqueues[cpu].cur_tid : -1;
    dbg_com_str("[exc] tid="); dbg_com_hex((uint64_t)(tid >= 0 ? tid : 0));
    if (tid >= 0 && tid < MAX_TASKS) {
        dbg_com_str(" name="); dbg_com_str(tasks[tid].name);
        dbg_com_str(" base="); dbg_com_hex(tasks[tid].user_mem_base);
        dbg_com_str(" sz="); dbg_com_hex(tasks[tid].user_mem_size);
    }
    dbg_com_str(" vec="); dbg_com_hex(vec);
    dbg_com_str(" err="); dbg_com_hex(err);
    dbg_com_str(" rip="); dbg_com_hex(rip);
    dbg_com_str(" cr2="); dbg_com_hex(cr2);
    uint64_t op = 0;
    uint64_t target_cr3 = (tid >= 0 && tid < MAX_TASKS) ? tasks[tid].cr3 : 0;
    if (copy_from_user_cr3_safe(target_cr3, &op, rip, sizeof(op)) == 0) {
        dbg_com_str(" op="); dbg_com_hex(op);
    } else {
        dbg_com_str(" op=<unmapped>");
    }
    dbg_com_str("\n");
    sched_exit_group(0xDEAD0000ULL | (vec & 0xFF));
    return 0;
}

int sched_fork_user_process(void) {
    int cpu = smp_current_cpu();
    if (cpu < 0 || cpu >= MAX_CPUS) return -1;

    uint64_t flags = ticket_lock_irqsave(&task_table_lock);
    int ptid = runqueues[cpu].cur_tid;
    if (ptid < 0 || ptid >= MAX_TASKS || !tasks[ptid].is_user ||
        tasks[ptid].state == TASK_DYING) {
        ticket_unlock_irqrestore(&task_table_lock, flags);
        return -1;
    }
    ticket_unlock_irqrestore(&task_table_lock, flags);

    uint64_t child_cr3 = 0, cmem_base = 0, cmem_size = 0;
    int cslot = -1;
    if (vm_fork_prepare(ptid, &child_cr3, &cmem_base, &cmem_size, &cslot) != 0) {
        return -1;
    }

    flags = ticket_lock_irqsave(&task_table_lock);
    int ctid = -1;
    for (int i = 0; i < MAX_TASKS; i++) {
        if (tasks[i].state == TASK_FREE) { ctid = i; break; }
    }
    if (ctid < 0 || tasks[ptid].state == TASK_DYING) {
        ticket_unlock_irqrestore(&task_table_lock, flags);
        vm_fork_abort(cslot, child_cr3);
        return -1;
    }

    task_t* parent = &tasks[ptid];
    const pt_regs_t* pregs = pt_regs_from_kstack_top(parent->kstack_top);
    int target_cpu = pick_least_loaded_cpu();

    task_t* t = &tasks[ctid];
    t->id = ctid;
    t->tgid = ctid;
    t->wake_pending = 0;
    t->on_cpu = 0;
    t->needs_reap = 0;
    t->zombie_after_reap = 0;
    t->in_rq = 0;
    t->rq_prev = -1;
    t->rq_next = -1;
    t->cpu_id = target_cpu;
    t->is_user = 1;
    t->user_mem_base = cmem_base;
    t->user_mem_size = cmem_size;
    t->user_heap_start = parent->user_heap_start;
    t->user_heap_end = parent->user_heap_end;
    t->fs_base = parent->fs_base;
    t->cr3 = child_cr3;
    t->sleep_until_tick = 0;
    t->exit_code = 0;
    t->ticks_used = 0;
    copy_name(t->name, parent->name);
    for (int k = 0; k < 256; k++) t->exe_path[k] = parent->exe_path[k];

    t->prio = parent->prio;
    t->weight = parent->weight;
    t->base_slice = parent->base_slice;
    t->slice_left = t->base_slice;
    t->boost_ticks = 3;
    t->vruntime = runqueues[target_cpu].min_vruntime;

    uint64_t ktop = (uint64_t)(task_kstacks[ctid] + TASK_KSTACK_SIZE);
    t->kstack_top = ktop;
    t->rsp = build_child_switch_frame(ktop, pregs, 0);
    make_task_runnable_locked(ctid, 3);
    ticket_unlock_irqrestore(&task_table_lock, flags);

    exec_register_task_slot(ctid, cslot);
    return ctid;
}

int sched_current_tid(void) {
    int cpu = smp_current_cpu();
    if (cpu < 0 || cpu >= MAX_CPUS) return -1;
    return runqueues[cpu].cur_tid;
}

int sched_current_tgid(void) {
    int cpu = smp_current_cpu();
    if (cpu < 0 || cpu >= MAX_CPUS) return -1;
    int tid = runqueues[cpu].cur_tid;
    if (tid < 0 || tid >= MAX_TASKS) return -1;
    return tasks[tid].tgid;
}

void sched_set_task_exe_path(int tid, const char* path) {
    if (tid < 0 || tid >= MAX_TASKS || !path) return;
    uint64_t flags = ticket_lock_irqsave(&task_table_lock);
    int i = 0;
    while (path[i] != '\0' && i < 255) {
        tasks[tid].exe_path[i] = path[i];
        i++;
    }
    tasks[tid].exe_path[i] = '\0';
    ticket_unlock_irqrestore(&task_table_lock, flags);
}

int sched_current_exe_path(char* out, int max_len) {
    if (!out || max_len <= 1) return 0;
    int cpu = smp_current_cpu();
    if (cpu < 0 || cpu >= MAX_CPUS) return 0;
    uint64_t flags = ticket_lock_irqsave(&task_table_lock);
    int tid = runqueues[cpu].cur_tid;
    if (tid < 0 || tid >= MAX_TASKS) {
        ticket_unlock_irqrestore(&task_table_lock, flags);
        return 0;
    }
    int leader = tasks[tid].tgid;
    const char* src = (leader >= 0 && leader < MAX_TASKS && tasks[leader].exe_path[0])
        ? tasks[leader].exe_path
        : tasks[tid].exe_path;
    int i = 0;
    while (src[i] != '\0' && i < max_len - 1) {
        out[i] = src[i];
        i++;
    }
    out[i] = '\0';
    ticket_unlock_irqrestore(&task_table_lock, flags);
    return i;
}

void sched_set_task_cr3(int tid, uint64_t cr3) {
    if (tid < 0 || tid >= MAX_TASKS) return;
    uint64_t flags = ticket_lock_irqsave(&task_table_lock);
    tasks[tid].cr3 = cr3;
    ticket_unlock_irqrestore(&task_table_lock, flags);
}

void sched_set_task_fs_base(int tid, uint64_t base) {
    if (tid < 0 || tid >= MAX_TASKS) return;
    uint64_t flags = ticket_lock_irqsave(&task_table_lock);
    tasks[tid].fs_base = base;
    ticket_unlock_irqrestore(&task_table_lock, flags);
}

void sched_set_current_fs_base(uint64_t base) {
    int cpu = smp_current_cpu();
    if (cpu < 0 || cpu >= MAX_CPUS) return;
    int tid = runqueues[cpu].cur_tid;
    if (tid >= 0 && tid < MAX_TASKS) tasks[tid].fs_base = base;
    gdt_set_fs_base(base);
}

uint64_t sched_get_current_fs_base(void) {
    int cpu = smp_current_cpu();
    if (cpu < 0 || cpu >= MAX_CPUS) return 0;
    int tid = runqueues[cpu].cur_tid;
    if (tid >= 0 && tid < MAX_TASKS) return tasks[tid].fs_base;
    return 0;
}
