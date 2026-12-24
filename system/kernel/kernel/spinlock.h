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
