#include <stdint.h>
#include "kernel.h"

#define TASK_KSTACK_SIZE (16 * 1024)

extern void posix_cleanup_task(int tid);

/*
 * Коммерческий гибридный планировщик (EEVDF + Windows 11 Foreground Boost + SMP Work Stealing)
 */
typedef struct {
    int id;
    int cpu_id;
    int is_user;
    task_state_t state;
    uint64_t rsp;
    uint64_t kstack_top;
    uint64_t user_mem_base;
    uint64_t user_mem_size;
    uint64_t fs_base;
    uint64_t exit_code;
    uint64_t ticks_used;
    char name[32];

    /* EEVDF / Interactive Boost поля */
    uint64_t vruntime;
    uint64_t weight;         /* 2048 = Interactive, 1024 = Normal, 512 = Batch */
    uint32_t slice_left;     /* Оставшийся квант времени (в тиках) */
    uint32_t base_slice;     /* Базовый квант для приоритета */
    uint32_t boost_ticks;    /* Временный буст интерактивности (после yield/старта) */
    uint8_t  prio;
} task_t;

static task_t tasks[MAX_TASKS];
static uint8_t task_kstacks[MAX_TASKS][TASK_KSTACK_SIZE] __attribute__((aligned(16)));

static int cpu_current_task[MAX_CPUS];
static uint64_t cpu_idle_rsp[MAX_CPUS];
static uint64_t cpu_ticks[MAX_CPUS];
static uint64_t cpu_min_vruntime[MAX_CPUS];
static int sched_ready = 0;

static spinlock_t sched_lock = SPINLOCK_INIT;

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

static void kthread_exit_trampoline(void) {
    sched_exit_current(0);
    while (1) { __asm__ volatile("hlt"); }
}

void init_scheduler(void) {
    uint64_t flags = spin_lock_irqsave(&sched_lock);
    for (int i = 0; i < MAX_TASKS; i++) {
        tasks[i].id = i;
        tasks[i].state = TASK_FREE;
        tasks[i].kstack_top = (uint64_t)(task_kstacks[i] + TASK_KSTACK_SIZE);
        tasks[i].fs_base = 0;
        tasks[i].vruntime = 0;
        tasks[i].weight = 1024;
        tasks[i].slice_left = 3;
        tasks[i].base_slice = 3;
        tasks[i].boost_ticks = 0;
        tasks[i].prio = PRIO_NORMAL;
    }
    for (int c = 0; c < MAX_CPUS; c++) {
        cpu_current_task[c] = -1;
        cpu_idle_rsp[c] = 0;
        cpu_ticks[c] = 0;
        cpu_min_vruntime[c] = 0;
    }
    sched_ready = 1;
    spin_unlock_irqrestore(&sched_lock, flags);
}

static uint64_t cpu_weighted_load_locked(int cpu_id) {
    uint64_t load = 0;
    for (int i = 0; i < MAX_TASKS; i++) {
        if (tasks[i].state == TASK_RUNNABLE && tasks[i].cpu_id == cpu_id) {
            load += tasks[i].weight;
        }
    }
    return load;
}

static int count_tasks_on_cpu_locked(int cpu_id) {
    int cnt = 0;
    for (int i = 0; i < MAX_TASKS; i++) {
        if (tasks[i].state == TASK_RUNNABLE && tasks[i].cpu_id == cpu_id) cnt++;
    }
    return cnt;
}

static int pick_least_loaded_cpu_locked(void) {
    int ncpus = smp_cpu_count();
    if (ncpus < 1) ncpus = 1;

    int best_cpu = 0;
    uint64_t best_load = cpu_weighted_load_locked(0);

    for (int c = 1; c < ncpus; c++) {
        if (!smp_is_cpu_online(c)) continue;
        uint64_t load = cpu_weighted_load_locked(c);
        if (load < best_load) {
            best_load = load;
            best_cpu = c;
        }
    }
    return best_cpu;
}

static int steal_task_for_cpu_locked(int target_cpu) {
    int ncpus = smp_cpu_count();
    if (ncpus <= 1) return -1;

    int busiest_cpu = -1;
    int max_cnt = 1;
    for (int c = 0; c < ncpus; c++) {
        if (c == target_cpu || !smp_is_cpu_online(c)) continue;
        int cnt = count_tasks_on_cpu_locked(c);
        if (cnt > max_cnt) {
            max_cnt = cnt;
            busiest_cpu = c;
        }
    }
    if (busiest_cpu < 0) return -1;

    int cur_on_busiest = cpu_current_task[busiest_cpu];
    for (int i = 0; i < MAX_TASKS; i++) {
        if (tasks[i].state == TASK_RUNNABLE && tasks[i].cpu_id == busiest_cpu && i != cur_on_busiest) {
            tasks[i].cpu_id = target_cpu;
            tasks[i].vruntime = cpu_min_vruntime[target_cpu];
            return i;
        }
    }
    return -1;
}

static int pick_next_eevdf_locked(int cpu_id) {
    int best_tid = -1;
    uint64_t best_score = (uint64_t)-1;
    uint64_t min_vr = (uint64_t)-1;

    for (int i = 0; i < MAX_TASKS; i++) {
        if (tasks[i].state != TASK_RUNNABLE || tasks[i].cpu_id != cpu_id) continue;
        if (tasks[i].vruntime < min_vr) min_vr = tasks[i].vruntime;

        uint64_t eff_vr = tasks[i].vruntime;
        if (tasks[i].boost_ticks > 0) {
            eff_vr = (eff_vr > 4096) ? (eff_vr - 4096) : 0;
        }
        if (eff_vr < best_score) {
            best_score = eff_vr;
            best_tid = i;
        }
    }

    if (min_vr != (uint64_t)-1) {
        cpu_min_vruntime[cpu_id] = min_vr;
    }
    return best_tid;
}

static uint64_t sched_switch_internal(uint64_t current_rsp, int is_timer_tick) {
    if (!sched_ready) return current_rsp;

    int cpu = smp_current_cpu();
    if (cpu < 0 || cpu >= MAX_CPUS) return current_rsp;

    uint64_t flags = spin_lock_irqsave(&sched_lock);

    if (is_timer_tick) cpu_ticks[cpu]++;

    int cur_tid = cpu_current_task[cpu];
    if (cur_tid >= 0 && cur_tid < MAX_TASKS) {
        task_t* cur = &tasks[cur_tid];
        cur->rsp = current_rsp;

        if (is_timer_tick && cur->state == TASK_RUNNABLE) {
            cur->ticks_used++;
            uint64_t delta = (1024ULL * 1024ULL) / (cur->weight ? cur->weight : 1024ULL);
            cur->vruntime += delta;
            if (cur->boost_ticks > 0) cur->boost_ticks--;

            if (cur->slice_left > 1) {
                cur->slice_left--;
                spin_unlock_irqrestore(&sched_lock, flags);
                return current_rsp;
            }
            cur->slice_left = cur->base_slice;
        } else if (!is_timer_tick && cur->state == TASK_RUNNABLE) {
            cur->boost_ticks = 3;
            cur->slice_left = cur->base_slice;
        }
    } else {
        cpu_idle_rsp[cpu] = current_rsp;
    }

    int next_tid = pick_next_eevdf_locked(cpu);
    if (next_tid < 0) {
        next_tid = steal_task_for_cpu_locked(cpu);
    }

    if (cpu == 0 && cur_tid >= 0 && !is_timer_tick && cpu_idle_rsp[0] != 0 && next_tid == cur_tid) {
        cpu_current_task[cpu] = -1;
        gdt_set_tss_rsp0(cpu, gdt_get_cpu_stack_top(cpu));
        gdt_set_fs_base(0);
        uint64_t ret = cpu_idle_rsp[cpu];
        spin_unlock_irqrestore(&sched_lock, flags);
        return ret;
    }

    if (next_tid >= 0) {
        cpu_current_task[cpu] = next_tid;
        if (tasks[next_tid].slice_left == 0) tasks[next_tid].slice_left = tasks[next_tid].base_slice;
        gdt_set_tss_rsp0(cpu, tasks[next_tid].kstack_top);
        gdt_set_fs_base(tasks[next_tid].fs_base);
        uint64_t ret = tasks[next_tid].rsp;
        spin_unlock_irqrestore(&sched_lock, flags);
        return ret;
    }

    if (cur_tid >= 0 && cpu_idle_rsp[cpu] != 0) {
        cpu_current_task[cpu] = -1;
        gdt_set_tss_rsp0(cpu, gdt_get_cpu_stack_top(cpu));
        gdt_set_fs_base(0);
        uint64_t ret = cpu_idle_rsp[cpu];
        spin_unlock_irqrestore(&sched_lock, flags);
        return ret;
    }

    spin_unlock_irqrestore(&sched_lock, flags);
    return current_rsp;
}

uint64_t sched_tick(uint64_t current_rsp) {
    return sched_switch_internal(current_rsp, 1);
}

uint64_t sched_yield_c(uint64_t current_rsp) {
    return sched_switch_internal(current_rsp, 0);
}

void sched_yield(void) {
    __asm__ volatile("int $0x81");
}

static int sched_create_task_internal(const char* name, int is_user,
                                      uint64_t entry, uint64_t arg_or_rsp,
                                      uint64_t mem_base, uint64_t mem_size) {
    uint64_t flags = spin_lock_irqsave(&sched_lock);

    int tid = -1;
    for (int i = 0; i < MAX_TASKS; i++) {
        if (tasks[i].state == TASK_FREE) {
            tid = i;
            break;
        }
    }
    if (tid < 0) {
        spin_unlock_irqrestore(&sched_lock, flags);
        return -1;
    }

    task_t* t = &tasks[tid];
    t->id = tid;
    t->cpu_id = pick_least_loaded_cpu_locked();
    t->is_user = is_user;
    t->user_mem_base = mem_base;
    t->user_mem_size = mem_size;
    t->fs_base = 0;
    t->exit_code = 0;
    t->ticks_used = 0;
    copy_name(t->name, name);

    if (name && (str_eq_prefix(name, "/de") || str_eq_prefix(name, "de"))) {
        t->prio = PRIO_INTERACTIVE;
        t->weight = 2048;
        t->base_slice = 4;
        t->boost_ticks = 4;
    } else {
        t->prio = PRIO_NORMAL;
        t->weight = 1024;
        t->base_slice = 3;
        t->boost_ticks = 2;
    }
    t->slice_left = t->base_slice;
    t->vruntime = cpu_min_vruntime[t->cpu_id];

    uint64_t ktop = (uint64_t)(task_kstacks[tid] + TASK_KSTACK_SIZE);
    t->kstack_top = ktop;

    uint64_t* sp = (uint64_t*)ktop;
    uint64_t target_rsp = arg_or_rsp;

    if (!is_user) {
        *(--sp) = (uint64_t)kthread_exit_trampoline;
        target_rsp = (uint64_t)sp;
        sp = (uint64_t*)(ktop - 16);
    }

    *(--sp) = is_user ? USER_DS : KERNEL_DS;
    *(--sp) = target_rsp;
    *(--sp) = 0x202ULL;
    *(--sp) = is_user ? USER_CS : KERNEL_CS;
    *(--sp) = entry;

    *(--sp) = 0; *(--sp) = 0;
    *(--sp) = is_user ? 0 : arg_or_rsp;
    *(--sp) = 0; *(--sp) = 0; *(--sp) = 0; *(--sp) = 0;
    *(--sp) = 0; *(--sp) = 0; *(--sp) = 0; *(--sp) = 0;
    *(--sp) = 0; *(--sp) = 0; *(--sp) = 0; *(--sp) = 0;

    t->rsp = (uint64_t)sp;
    t->state = TASK_RUNNABLE;

    spin_unlock_irqrestore(&sched_lock, flags);
    return tid;
}

int sched_spawn_kthread(const char* name, void (*entry)(uint64_t arg), uint64_t arg) {
    return sched_create_task_internal(name, 0, (uint64_t)entry, arg, 0, 0);
}

int sched_spawn_user(const char* name, uint64_t entry, uint64_t user_rsp,
                     uint64_t mem_base, uint64_t mem_size) {
    return sched_create_task_internal(name, 1, entry, user_rsp, mem_base, mem_size);
}

uint64_t sched_wait(int task_id) {
    if (task_id < 0 || task_id >= MAX_TASKS) return (uint64_t)-1;

    while (1) {
        uint64_t flags = spin_lock_irqsave(&sched_lock);
        if (tasks[task_id].state == TASK_ZOMBIE) {
            uint64_t code = tasks[task_id].exit_code;
            tasks[task_id].state = TASK_FREE;
            spin_unlock_irqrestore(&sched_lock, flags);
            return code;
        }
        if (tasks[task_id].state == TASK_FREE) {
            spin_unlock_irqrestore(&sched_lock, flags);
            return 0;
        }
        spin_unlock_irqrestore(&sched_lock, flags);
        sched_yield();
        __asm__ volatile("sti; hlt");
    }
}

void sched_exit_current(uint64_t code) {
    int cpu = smp_current_cpu();
    int tid_to_clean = -1;
    uint64_t flags = spin_lock_irqsave(&sched_lock);
    int tid = (cpu >= 0 && cpu < MAX_CPUS) ? cpu_current_task[cpu] : -1;
    if (tid >= 0 && tid < MAX_TASKS) {
        tasks[tid].exit_code = code;
        tasks[tid].state = TASK_ZOMBIE;
        tid_to_clean = tid;
    }
    spin_unlock_irqrestore(&sched_lock, flags);

    if (tid_to_clean >= 0) {
        posix_cleanup_task(tid_to_clean);
    }

    while (1) {
        sched_yield();
        __asm__ volatile("sti; hlt");
    }
}

int sched_current_tid(void) {
    int cpu = smp_current_cpu();
    if (cpu < 0 || cpu >= MAX_CPUS) return -1;
    return cpu_current_task[cpu];
}

void sched_set_current_fs_base(uint64_t base) {
    int cpu = smp_current_cpu();
    if (cpu < 0 || cpu >= MAX_CPUS) return;
    int tid = cpu_current_task[cpu];
    if (tid >= 0 && tid < MAX_TASKS) {
        tasks[tid].fs_base = base;
    }
    gdt_set_fs_base(base);
}

uint64_t sched_get_current_fs_base(void) {
    int cpu = smp_current_cpu();
    if (cpu < 0 || cpu >= MAX_CPUS) return 0;
    int tid = cpu_current_task[cpu];
    if (tid >= 0 && tid < MAX_TASKS) {
        return tasks[tid].fs_base;
    }
    return 0;
}

int sched_current_user_bounds(uint64_t* base_out, uint64_t* size_out) {
    int cpu = smp_current_cpu();
    if (cpu < 0 || cpu >= MAX_CPUS) return 0;
    int tid = cpu_current_task[cpu];
    if (tid < 0 || tid >= MAX_TASKS) return 0;
    if (!tasks[tid].is_user) return 0;
    *base_out = tasks[tid].user_mem_base;
    *size_out = tasks[tid].user_mem_size;
    return 1;
}

uint64_t sched_get_total_ticks(void) {
    uint64_t sum = 0;
    int n = smp_cpu_count();
    for (int i = 0; i < n; i++) sum += cpu_ticks[i];
    return sum;
}

int sched_get_cpu_task_count(int cpu_id) {
    uint64_t flags = spin_lock_irqsave(&sched_lock);
    int cnt = count_tasks_on_cpu_locked(cpu_id);
    spin_unlock_irqrestore(&sched_lock, flags);
    return cnt;
}

uint64_t sched_get_cpu_ticks(int cpu_id) {
    if (cpu_id < 0 || cpu_id >= MAX_CPUS) return 0;
    return cpu_ticks[cpu_id];
}

int sched_snapshot_tasks(task_info_t* out, int max_items) {
    uint64_t flags = spin_lock_irqsave(&sched_lock);
    int n = 0;
    for (int i = 0; i < MAX_TASKS && n < max_items; i++) {
        if (tasks[i].state != TASK_FREE) {
            out[n].id = tasks[i].id;
            out[n].cpu_id = tasks[i].cpu_id;
            out[n].is_user = tasks[i].is_user;
            out[n].state = tasks[i].state;
            out[n].ticks_used = tasks[i].ticks_used;
            copy_name(out[n].name, tasks[i].name);
            n++;
        }
    }
    spin_unlock_irqrestore(&sched_lock, flags);
    return n;
}
