#include <stdint.h>
#include "kernel.h"

#define TASK_KSTACK_SIZE (16 * 1024)

extern void posix_cleanup_task(int tid);

/*
 * SMP-планировщик (EEVDF с бустом интерактивных задач и work stealing).
 * Поддерживает группы потоков (tgid), clone/fork, futex-блокировки и fs_base.
 */
typedef struct {
    int id;
    int tgid;
    int cpu_id;
    int is_user;
    int wake_pending;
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

    /* EEVDF / Interactive Boost поля */
    uint64_t vruntime;
    uint64_t weight;         /* 2048 = интерактивный, 1024 = обычный, 512 = фоновый */
    uint32_t slice_left;     /* Оставшийся квант времени (в тиках) */
    uint32_t base_slice;     /* Базовый квант для приоритета */
    uint32_t boost_ticks;    /* Временный буст интерактивности */
    uint8_t  prio;
} task_t;

static task_t tasks[MAX_TASKS];
static uint8_t task_kstacks[MAX_TASKS][TASK_KSTACK_SIZE] __attribute__((aligned(16)));

static int cpu_current_task[MAX_CPUS];
static uint64_t cpu_idle_rsp[MAX_CPUS];
static uint64_t cpu_ticks[MAX_CPUS];
static uint64_t cpu_min_vruntime[MAX_CPUS];
static int sched_ready = 0;
static uint64_t kernel_cr3 = 0;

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
    kernel_cr3 = read_cr3_reg();
    for (int i = 0; i < MAX_TASKS; i++) {
        tasks[i].id = i;
        tasks[i].tgid = i;
        tasks[i].wake_pending = 0;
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

    if (is_timer_tick) {
        cpu_ticks[cpu]++;
        uint64_t total_t = 0;
        int ncpus = smp_cpu_count();
        for (int c = 0; c < ncpus; c++) total_t += cpu_ticks[c];
        for (int i = 0; i < MAX_TASKS; i++) {
            if (tasks[i].state == TASK_BLOCKED && tasks[i].sleep_until_tick != 0 &&
                total_t >= tasks[i].sleep_until_tick) {
                tasks[i].sleep_until_tick = 0;
                tasks[i].state = TASK_RUNNABLE;
                tasks[i].boost_ticks = 3;
            }
        }
    }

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
        switch_cr3_if_needed(kernel_cr3);
        uint64_t ret = cpu_idle_rsp[cpu];
        spin_unlock_irqrestore(&sched_lock, flags);
        return ret;
    }

    if (next_tid >= 0) {
        cpu_current_task[cpu] = next_tid;
        if (tasks[next_tid].slice_left == 0) tasks[next_tid].slice_left = tasks[next_tid].base_slice;
        gdt_set_tss_rsp0(cpu, tasks[next_tid].kstack_top);
        gdt_set_fs_base(tasks[next_tid].fs_base);
        switch_cr3_if_needed(tasks[next_tid].cr3 ? tasks[next_tid].cr3 : kernel_cr3);
        uint64_t ret = tasks[next_tid].rsp;
        spin_unlock_irqrestore(&sched_lock, flags);
        return ret;
    }

    if (cur_tid >= 0 && cpu_idle_rsp[cpu] != 0) {
        cpu_current_task[cpu] = -1;
        gdt_set_tss_rsp0(cpu, gdt_get_cpu_stack_top(cpu));
        gdt_set_fs_base(0);
        switch_cr3_if_needed(kernel_cr3);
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
    t->tgid = tid;
    t->wake_pending = 0;
    t->cpu_id = pick_least_loaded_cpu_locked();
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

/*
 * Клонирование пользовательского потока (CLONE_VM | CLONE_THREAD | CLONE_SETTLS).
 * Читает сохранённый фрейм из linux_syscall_entry_asm на стеке родителя.
 */
int sched_clone_user_thread(uint64_t child_rsp, uint64_t tls_base, int has_tls) {
    int cpu = smp_current_cpu();
    if (cpu < 0 || cpu >= MAX_CPUS) return -1;

    uint64_t flags = spin_lock_irqsave(&sched_lock);
    int ptid = cpu_current_task[cpu];
    if (ptid < 0 || ptid >= MAX_TASKS || !tasks[ptid].is_user) {
        spin_unlock_irqrestore(&sched_lock, flags);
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
        spin_unlock_irqrestore(&sched_lock, flags);
        return -1;
    }

    task_t* parent = &tasks[ptid];
    uint64_t ptop = parent->kstack_top;
    /* Смещения соответствуют linux_syscall_entry_asm в interrupts.asm */
    uint64_t p_user_rsp = *(const uint64_t*)(ptop - 16);
    uint64_t p_rflags   = *(const uint64_t*)(ptop - 24);
    uint64_t p_rip      = *(const uint64_t*)(ptop - 40);
    uint64_t p_rbx      = *(const uint64_t*)(ptop - 48);
    uint64_t p_rbp      = *(const uint64_t*)(ptop - 56);
    uint64_t p_r12      = *(const uint64_t*)(ptop - 64);
    uint64_t p_r13      = *(const uint64_t*)(ptop - 72);
    uint64_t p_r14      = *(const uint64_t*)(ptop - 80);
    uint64_t p_r15      = *(const uint64_t*)(ptop - 88);
    uint64_t p_rdi      = *(const uint64_t*)(ptop - 96);
    uint64_t p_rsi      = *(const uint64_t*)(ptop - 104);
    uint64_t p_rdx      = *(const uint64_t*)(ptop - 112);
    uint64_t p_r8       = *(const uint64_t*)(ptop - 120);
    uint64_t p_r9       = *(const uint64_t*)(ptop - 128);
    uint64_t p_r10      = *(const uint64_t*)(ptop - 136);

    task_t* t = &tasks[ctid];
    t->id = ctid;
    t->tgid = parent->tgid;
    t->wake_pending = 0;
    t->cpu_id = pick_least_loaded_cpu_locked();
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
    t->vruntime = cpu_min_vruntime[t->cpu_id];

    uint64_t ktop = (uint64_t)(task_kstacks[ctid] + TASK_KSTACK_SIZE);
    t->kstack_top = ktop;
    uint64_t* sp = (uint64_t*)ktop;

    *(--sp) = USER_DS;
    *(--sp) = (child_rsp != 0) ? child_rsp : p_user_rsp;
    *(--sp) = p_rflags | 0x200ULL;
    *(--sp) = USER_CS;
    *(--sp) = p_rip;

    /* Порядок push должен совпадать с pop в timer_handler_asm / sched_yield_asm */
    *(--sp) = 0;        /* rax = 0 в дочернем потоке */
    *(--sp) = p_rbx;    /* rbx */
    *(--sp) = p_rip;    /* rcx */
    *(--sp) = p_rdx;    /* rdx */
    *(--sp) = p_rsi;    /* rsi */
    *(--sp) = p_rdi;    /* rdi */
    *(--sp) = p_rbp;    /* rbp */
    *(--sp) = p_r8;     /* r8  */
    *(--sp) = p_r9;     /* r9 (в musl __clone здесь лежит func!) */
    *(--sp) = p_r10;    /* r10 */
    *(--sp) = p_rflags; /* r11 */
    *(--sp) = p_r12;  /* r12 */
    *(--sp) = p_r13;  /* r13 */
    *(--sp) = p_r14;  /* r14 */
    *(--sp) = p_r15;  /* r15 */

    t->rsp = (uint64_t)sp;
    t->state = TASK_RUNNABLE;

    spin_unlock_irqrestore(&sched_lock, flags);
    return ctid;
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
    uint64_t flags = spin_lock_irqsave(&sched_lock);
    int tid = (cpu >= 0 && cpu < MAX_CPUS) ? cpu_current_task[cpu] : -1;
    int tid_to_clean = -1;
    if (tid >= 0 && tid < MAX_TASKS) {
        tasks[tid].exit_code = code;
        /* Дочерние потоки (tid != tgid) освобождаются сразу после очистки POSIX,
         * чтобы не исчерпать слоты MAX_TASKS при создании/завершении потоков */
        tasks[tid].state = (tasks[tid].tgid == tid) ? TASK_ZOMBIE : TASK_FREE;
        tid_to_clean = tid;
    }
    spin_unlock_irqrestore(&sched_lock, flags);
    if (tid_to_clean >= 0) posix_cleanup_task(tid_to_clean);

    while (1) {
        sched_yield();
        __asm__ volatile("sti; hlt");
    }
}

void sched_exit_group(uint64_t code) {
    int cpu = smp_current_cpu();
    uint64_t flags = spin_lock_irqsave(&sched_lock);
    int cur = (cpu >= 0 && cpu < MAX_CPUS) ? cpu_current_task[cpu] : -1;
    if (cur < 0 || cur >= MAX_TASKS) {
        spin_unlock_irqrestore(&sched_lock, flags);
        return;
    }
    int my_tgid = tasks[cur].tgid;
    int to_clean[MAX_TASKS];
    int clean_cnt = 0;

    for (int i = 0; i < MAX_TASKS; i++) {
        if (tasks[i].state != TASK_FREE && tasks[i].tgid == my_tgid) {
            tasks[i].exit_code = code;
            tasks[i].state = (i == my_tgid) ? TASK_ZOMBIE : TASK_FREE;
            to_clean[clean_cnt++] = i;
        }
    }
    spin_unlock_irqrestore(&sched_lock, flags);

    for (int i = 0; i < clean_cnt; i++) {
        posix_cleanup_task(to_clean[i]);
    }

    while (1) {
        sched_yield();
        __asm__ volatile("sti; hlt");
    }
}

void sched_prepare_block_current(void) {
    int cpu = smp_current_cpu();
    if (cpu < 0 || cpu >= MAX_CPUS) return;
    uint64_t flags = spin_lock_irqsave(&sched_lock);
    int tid = cpu_current_task[cpu];
    if (tid >= 0 && tid < MAX_TASKS) {
        tasks[tid].wake_pending = 0;
        tasks[tid].sleep_until_tick = 0;
    }
    spin_unlock_irqrestore(&sched_lock, flags);
}

void sched_block_current_until(uint64_t wake_tick) {
    int cpu = smp_current_cpu();
    if (cpu < 0 || cpu >= MAX_CPUS) return;
    uint64_t flags = spin_lock_irqsave(&sched_lock);
    int tid = cpu_current_task[cpu];
    if (tid >= 0 && tid < MAX_TASKS) {
        if (tasks[tid].wake_pending) {
            tasks[tid].wake_pending = 0;
            tasks[tid].sleep_until_tick = 0;
            spin_unlock_irqrestore(&sched_lock, flags);
            return;
        }
        tasks[tid].sleep_until_tick = wake_tick;
        tasks[tid].state = TASK_BLOCKED;
    }
    spin_unlock_irqrestore(&sched_lock, flags);
    sched_yield();
}

void sched_block_current(void) {
    sched_block_current_until(0);
}

int sched_wake_task(int tid) {
    if (tid < 0 || tid >= MAX_TASKS) return 0;
    uint64_t flags = spin_lock_irqsave(&sched_lock);
    int woken = 0;
    if (tasks[tid].state == TASK_BLOCKED) {
        tasks[tid].sleep_until_tick = 0;
        tasks[tid].state = TASK_RUNNABLE;
        tasks[tid].boost_ticks = 4;
        woken = 1;
    } else if (tasks[tid].state == TASK_RUNNABLE) {
        tasks[tid].wake_pending = 1;
        woken = 1;
    }
    spin_unlock_irqrestore(&sched_lock, flags);
    return woken;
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

void sched_set_user_heap(int tid, uint64_t heap_start, uint64_t heap_end) {
    if (tid < 0 || tid >= MAX_TASKS) return;
    uint64_t flags = spin_lock_irqsave(&sched_lock);
    tasks[tid].user_heap_start = heap_start;
    tasks[tid].user_heap_end = heap_end;
    spin_unlock_irqrestore(&sched_lock, flags);
}

int sched_current_heap_bounds(uint64_t* start_out, uint64_t* end_out) {
    int cpu = smp_current_cpu();
    if (cpu < 0 || cpu >= MAX_CPUS) return 0;
    int tid = cpu_current_task[cpu];
    if (tid < 0 || tid >= MAX_TASKS) return 0;
    if (!tasks[tid].is_user || tasks[tid].user_heap_end <= tasks[tid].user_heap_start) return 0;
    *start_out = tasks[tid].user_heap_start;
    *end_out = tasks[tid].user_heap_end;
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
            out[n].rsp = tasks[i].rsp;
            out[n].kstack_top = tasks[i].kstack_top;
            out[n].user_mem_base = tasks[i].user_mem_base;
            out[n].user_mem_size = tasks[i].user_mem_size;
            out[n].exit_code = tasks[i].exit_code;
            out[n].ticks_used = tasks[i].ticks_used;
            copy_name(out[n].name, tasks[i].name);
            n++;
        }
    }
    spin_unlock_irqrestore(&sched_lock, flags);
    return n;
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
extern void exec_register_task_slot(int tid, int slot);

int sched_exc_dbg(uint64_t vec, uint64_t err, uint64_t rip, uint64_t cr2) {
    if (vec == 14 && (err & 0x04ULL) != 0 && cr2 >= 0x1000ULL) {
        int cpu = smp_current_cpu();
        int tid = (cpu >= 0 && cpu < MAX_CPUS) ? cpu_current_task[cpu] : -1;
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
    int tid = (cpu >= 0 && cpu < MAX_CPUS) ? cpu_current_task[cpu] : -1;
    dbg_com_str("[exc] tid="); dbg_com_hex((uint64_t)(tid >= 0 ? tid : 0));
    if (tid >= 0 && tid < MAX_TASKS) { dbg_com_str(" name="); dbg_com_str(tasks[tid].name); dbg_com_str(" base="); dbg_com_hex(tasks[tid].user_mem_base); dbg_com_str(" sz="); dbg_com_hex(tasks[tid].user_mem_size); }
    dbg_com_str(" vec="); dbg_com_hex(vec);
    dbg_com_str(" err="); dbg_com_hex(err);
    dbg_com_str(" rip="); dbg_com_hex(rip);
    dbg_com_str(" cr2="); dbg_com_hex(cr2);
    if (rip >= 0x1000ULL && rip < 0x0000800000000000ULL) {
        dbg_com_str(" op="); dbg_com_hex(*(const uint64_t*)rip);
    }
    dbg_com_str("\n");
    sched_exit_group(0xDEAD0000ULL | (vec & 0xFF));
    return 0;
}

int sched_fork_user_process(void) {
    int cpu = smp_current_cpu();
    if (cpu < 0 || cpu >= MAX_CPUS) return -1;

    uint64_t flags = spin_lock_irqsave(&sched_lock);
    int ptid = cpu_current_task[cpu];
    if (ptid < 0 || ptid >= MAX_TASKS || !tasks[ptid].is_user) {
        spin_unlock_irqrestore(&sched_lock, flags);
        return -1;
    }
    spin_unlock_irqrestore(&sched_lock, flags);

    uint64_t child_cr3 = 0, cmem_base = 0, cmem_size = 0;
    int cslot = -1;
    if (vm_fork_prepare(ptid, &child_cr3, &cmem_base, &cmem_size, &cslot) != 0) {
        return -1;
    }

    flags = spin_lock_irqsave(&sched_lock);
    int ctid = -1;
    for (int i = 0; i < MAX_TASKS; i++) {
        if (tasks[i].state == TASK_FREE) { ctid = i; break; }
    }
    if (ctid < 0) {
        spin_unlock_irqrestore(&sched_lock, flags);
        return -1;
    }

    task_t* parent = &tasks[ptid];
    uint64_t ptop = parent->kstack_top;
    uint64_t p_user_rsp = *(const uint64_t*)(ptop - 16);
    uint64_t p_rflags   = *(const uint64_t*)(ptop - 24);
    uint64_t p_rip      = *(const uint64_t*)(ptop - 40);
    uint64_t p_rbx      = *(const uint64_t*)(ptop - 48);
    uint64_t p_rbp      = *(const uint64_t*)(ptop - 56);
    uint64_t p_r12      = *(const uint64_t*)(ptop - 64);
    uint64_t p_r13      = *(const uint64_t*)(ptop - 72);
    uint64_t p_r14      = *(const uint64_t*)(ptop - 80);
    uint64_t p_r15      = *(const uint64_t*)(ptop - 88);
    uint64_t p_rdi      = *(const uint64_t*)(ptop - 96);
    uint64_t p_rsi      = *(const uint64_t*)(ptop - 104);
    uint64_t p_rdx      = *(const uint64_t*)(ptop - 112);
    uint64_t p_r8       = *(const uint64_t*)(ptop - 120);
    uint64_t p_r9       = *(const uint64_t*)(ptop - 128);
    uint64_t p_r10      = *(const uint64_t*)(ptop - 136);

    task_t* t = &tasks[ctid];
    t->id = ctid;
    t->tgid = ctid;
    t->wake_pending = 0;
    t->cpu_id = pick_least_loaded_cpu_locked();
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
    t->vruntime = cpu_min_vruntime[t->cpu_id];

    uint64_t ktop = (uint64_t)(task_kstacks[ctid] + TASK_KSTACK_SIZE);
    t->kstack_top = ktop;
    uint64_t* sp = (uint64_t*)ktop;

    *(--sp) = USER_DS;
    *(--sp) = p_user_rsp;
    *(--sp) = p_rflags | 0x200ULL;
    *(--sp) = USER_CS;
    *(--sp) = p_rip;

    *(--sp) = 0;        /* rax = 0 в дочернем процессе */
    *(--sp) = p_rbx;
    *(--sp) = p_rip;
    *(--sp) = p_rdx;
    *(--sp) = p_rsi;
    *(--sp) = p_rdi;
    *(--sp) = p_rbp;
    *(--sp) = p_r8;
    *(--sp) = p_r9;
    *(--sp) = p_r10;
    *(--sp) = p_rflags;
    *(--sp) = p_r12;
    *(--sp) = p_r13;
    *(--sp) = p_r14;
    *(--sp) = p_r15;

    t->rsp = (uint64_t)sp;
    t->state = TASK_RUNNABLE;
    spin_unlock_irqrestore(&sched_lock, flags);

    exec_register_task_slot(ctid, cslot);
    return ctid;
}
int sched_current_tid(void) {
    int cpu = smp_current_cpu();
    if (cpu < 0 || cpu >= MAX_CPUS) return -1;
    return cpu_current_task[cpu];
}
int sched_current_tgid(void) {
    int cpu = smp_current_cpu();
    if (cpu < 0 || cpu >= MAX_CPUS) return -1;
    int tid = cpu_current_task[cpu];
    if (tid < 0 || tid >= MAX_TASKS) return -1;
    return tasks[tid].tgid;
}
void sched_set_task_exe_path(int tid, const char* path) {
    if (tid < 0 || tid >= MAX_TASKS || !path) return;
    uint64_t flags = spin_lock_irqsave(&sched_lock);
    int i = 0;
    while (path[i] != '\0' && i < 255) {
        tasks[tid].exe_path[i] = path[i];
        i++;
    }
    tasks[tid].exe_path[i] = '\0';
    spin_unlock_irqrestore(&sched_lock, flags);
}

int sched_current_exe_path(char* out, int max_len) {
    if (!out || max_len <= 1) return 0;
    int cpu = smp_current_cpu();
    if (cpu < 0 || cpu >= MAX_CPUS) return 0;
    uint64_t flags = spin_lock_irqsave(&sched_lock);
    int tid = cpu_current_task[cpu];
    if (tid < 0 || tid >= MAX_TASKS) {
        spin_unlock_irqrestore(&sched_lock, flags);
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
    spin_unlock_irqrestore(&sched_lock, flags);
    return i;
}

void sched_set_task_cr3(int tid, uint64_t cr3) {
    if (tid < 0 || tid >= MAX_TASKS) return;
    uint64_t flags = spin_lock_irqsave(&sched_lock);
    tasks[tid].cr3 = cr3;
    spin_unlock_irqrestore(&sched_lock, flags);
}

void sched_set_task_fs_base(int tid, uint64_t base) {
    if (tid < 0 || tid >= MAX_TASKS) return;
    uint64_t flags = spin_lock_irqsave(&sched_lock);
    tasks[tid].fs_base = base;
    spin_unlock_irqrestore(&sched_lock, flags);
}
void sched_set_current_fs_base(uint64_t base) {
    int cpu = smp_current_cpu();
    if (cpu < 0 || cpu >= MAX_CPUS) return;
    int tid = cpu_current_task[cpu];
    if (tid >= 0 && tid < MAX_TASKS) tasks[tid].fs_base = base;
    gdt_set_fs_base(base);
}
uint64_t sched_get_current_fs_base(void) {
    int cpu = smp_current_cpu();
    if (cpu < 0 || cpu >= MAX_CPUS) return 0;
    int tid = cpu_current_task[cpu];
    if (tid >= 0 && tid < MAX_TASKS) return tasks[tid].fs_base;
    return 0;
}
