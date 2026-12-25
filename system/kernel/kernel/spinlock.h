#pragma once
#include <stdint.h>

typedef struct {
    volatile uint32_t locked;
} spinlock_t;

#define SPINLOCK_INIT { 0 }

/* Справедливый FIFO ticket-спинлок (используется для task_table_lock и per-CPU runqueue_lock). */
typedef struct {
    volatile uint32_t next_ticket;
    volatile uint32_t now_serving;
} ticket_lock_t;

#define TICKET_LOCK_INIT { 0, 0 }

static inline uint64_t irq_save_disable(void) {
    uint64_t flags;
    __asm__ volatile("pushfq; pop %0; cli" : "=r"(flags) :: "memory");
    return flags;
}

static inline void irq_restore(uint64_t flags) {
    if (flags & (1ULL << 9)) {
        __asm__ volatile("sti" ::: "memory");
    }
}

/* TTAS-спинлок */
static inline void spin_lock(spinlock_t* lock) {
    while (__sync_lock_test_and_set(&lock->locked, 1)) {
        while (lock->locked) {
            __asm__ volatile("pause" ::: "memory");
        }
    }
}

static inline void spin_unlock(spinlock_t* lock) {
    __sync_lock_release(&lock->locked);
}

static inline uint64_t spin_lock_irqsave(spinlock_t* lock) {
    uint64_t flags = irq_save_disable();
    spin_lock(lock);
    return flags;
}

static inline void spin_unlock_irqrestore(spinlock_t* lock, uint64_t flags) {
    spin_unlock(lock);
    irq_restore(flags);
}

/* Ticket-спинлок */
static inline void ticket_lock_init(ticket_lock_t* lock) {
    __atomic_store_n(&lock->next_ticket, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&lock->now_serving, 0, __ATOMIC_RELAXED);
}

static inline void ticket_lock(ticket_lock_t* lock) {
    uint32_t my_ticket = __atomic_fetch_add(&lock->next_ticket, 1, __ATOMIC_RELAXED);
    while (__atomic_load_n(&lock->now_serving, __ATOMIC_ACQUIRE) != my_ticket) {
        __asm__ volatile("pause" ::: "memory");
    }
}

static inline int ticket_trylock(ticket_lock_t* lock) {
    uint32_t serving = __atomic_load_n(&lock->now_serving, __ATOMIC_ACQUIRE);
    uint32_t expected = serving;
    return __atomic_compare_exchange_n(&lock->next_ticket, &expected, serving + 1,
                                       0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
}

static inline void ticket_unlock(ticket_lock_t* lock) {
    uint32_t next = __atomic_load_n(&lock->now_serving, __ATOMIC_RELAXED) + 1;
    __atomic_store_n(&lock->now_serving, next, __ATOMIC_RELEASE);
}

static inline uint64_t ticket_lock_irqsave(ticket_lock_t* lock) {
    uint64_t flags = irq_save_disable();
    ticket_lock(lock);
    return flags;
}

static inline void ticket_unlock_irqrestore(ticket_lock_t* lock, uint64_t flags) {
    ticket_unlock(lock);
    irq_restore(flags);
}

/* Writer-preferring RW-спинлок (исключает starvation писателей).
 * state: bit 31 = RWLOCK_WRITER, bits 0..30 = число активных читателей.
 * waiting_writers: число ожидающих писателей (новые читатели пропускают их вперёд).
 */
#define RWLOCK_WRITER 0x80000000u

typedef struct {
    volatile uint32_t state;
    volatile uint32_t waiting_writers;
} rwlock_t;

#define RWLOCK_INIT { 0, 0 }

static inline void rwlock_init(rwlock_t* lock) {
    __atomic_store_n(&lock->state, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&lock->waiting_writers, 0, __ATOMIC_RELAXED);
}

static inline void rwlock_read_lock(rwlock_t* lock) {
    for (;;) {
        uint32_t st = __atomic_load_n(&lock->state, __ATOMIC_RELAXED);
        uint32_t ww = __atomic_load_n(&lock->waiting_writers, __ATOMIC_ACQUIRE);
        if ((st & RWLOCK_WRITER) || ww != 0) {
            __asm__ volatile("pause" ::: "memory");
            continue;
        }
        if (__atomic_compare_exchange_n(&lock->state, &st, st + 1,
                                        1, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
            return;
        }
    }
}

static inline void rwlock_read_unlock(rwlock_t* lock) {
    __atomic_fetch_sub(&lock->state, 1, __ATOMIC_RELEASE);
}

static inline void rwlock_write_lock(rwlock_t* lock) {
    __atomic_fetch_add(&lock->waiting_writers, 1, __ATOMIC_ACQUIRE);
    for (;;) {
        uint32_t expected = 0;
        if (__atomic_compare_exchange_n(&lock->state, &expected, RWLOCK_WRITER,
                                        0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
            __atomic_fetch_sub(&lock->waiting_writers, 1, __ATOMIC_RELEASE);
            return;
        }
        __asm__ volatile("pause" ::: "memory");
    }
}

static inline void rwlock_write_unlock(rwlock_t* lock) {
    __atomic_store_n(&lock->state, 0, __ATOMIC_RELEASE);
}

static inline uint64_t rwlock_read_lock_irqsave(rwlock_t* lock) {
    uint64_t flags = irq_save_disable();
    rwlock_read_lock(lock);
    return flags;
}

static inline void rwlock_read_unlock_irqrestore(rwlock_t* lock, uint64_t flags) {
    rwlock_read_unlock(lock);
    irq_restore(flags);
}

static inline uint64_t rwlock_write_lock_irqsave(rwlock_t* lock) {
    uint64_t flags = irq_save_disable();
    rwlock_write_lock(lock);
    return flags;
}

static inline void rwlock_write_unlock_irqrestore(rwlock_t* lock, uint64_t flags) {
    rwlock_write_unlock(lock);
    irq_restore(flags);
}
