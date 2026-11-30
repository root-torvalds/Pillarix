#include "../kernel/kernel.h"
#include <stddef.h>
#include <stdint.h>

#define HEAP_ALIGN      16UL
#define MIN_SPLIT_BYTES 16UL
#define SHRINK_MIN_GAP  64UL

static inline unsigned long align_up(unsigned long n, unsigned long align) {
    return (n + align - 1UL) & ~(align - 1UL);
}

struct block_meta {
    unsigned long size;
    int is_free;
    struct block_meta *prev;
    struct block_meta *next;
};

static spinlock_t heap_lock = SPINLOCK_INIT;
struct block_meta *heap_start = NULL;

void *memset(void *ptr, int value, unsigned long num) {
    unsigned char *p = (unsigned char *)ptr;
    unsigned char byte = (unsigned char)value;

    while (num > 0 && ((uintptr_t)p & 7U) != 0) {
        *p++ = byte;
        num--;
    }

    if (num >= 8) {
        uint64_t word = (uint64_t)byte * 0x0101010101010101ULL;
        uint64_t *pw = (uint64_t *)p;
        while (num >= 8) {
            *pw++ = word;
            num -= 8;
        }
        p = (unsigned char *)pw;
    }

    while (num-- > 0) {
        *p++ = byte;
    }
    return ptr;
}

void *memcpy(void *dest, const void *src, unsigned long num) {
    unsigned char *d = (unsigned char *)dest;
    const unsigned char *s = (const unsigned char *)src;

    if ((((uintptr_t)d ^ (uintptr_t)s) & 7U) == 0) {
        while (num > 0 && ((uintptr_t)d & 7U) != 0) {
            *d++ = *s++;
            num--;
        }
        uint64_t *dw = (uint64_t *)d;
        const uint64_t *sw = (const uint64_t *)s;
        while (num >= 8) {
            *dw++ = *sw++;
            num -= 8;
        }
        d = (unsigned char *)dw;
        s = (const unsigned char *)sw;
    }

    while (num-- > 0) {
        *d++ = *s++;
    }
    return dest;
}

static void coalesce_block(struct block_meta *block) {
    if (block->next && block->next->is_free) {
        struct block_meta *victim = block->next;
        block->size += sizeof(struct block_meta) + victim->size;
        block->next = victim->next;
        if (block->next) {
            block->next->prev = block;
        }
    }

    if (block->prev && block->prev->is_free) {
        struct block_meta *prev = block->prev;
        prev->size += sizeof(struct block_meta) + block->size;
        prev->next = block->next;
        if (prev->next) {
            prev->next->prev = prev;
        }
    }
}

void init_heap(void *free_ram_start, unsigned long free_ram_size) {
    if (!free_ram_start || free_ram_size <= sizeof(struct block_meta)) {
        return;
    }

    uintptr_t raw = (uintptr_t)free_ram_start;
    uintptr_t aligned = (raw + HEAP_ALIGN - 1UL) & ~(uintptr_t)(HEAP_ALIGN - 1UL);
    unsigned long lost = (unsigned long)(aligned - raw);
    if (free_ram_size <= lost + sizeof(struct block_meta)) {
        return;
    }

    uint64_t flags = spin_lock_irqsave(&heap_lock);
    heap_start = (struct block_meta *)aligned;
    heap_start->size = free_ram_size - lost - sizeof(struct block_meta);
    heap_start->is_free = 1;
    heap_start->prev = NULL;
    heap_start->next = NULL;
    spin_unlock_irqrestore(&heap_lock, flags);
}

void *malloc(unsigned long size) {
    unsigned long req = align_up(size == 0 ? 1UL : size, HEAP_ALIGN);
    uint64_t flags = spin_lock_irqsave(&heap_lock);

    struct block_meta *cur = heap_start;
    while (cur) {
        if (cur->is_free && cur->size >= req) {
            if (cur->size >= req + sizeof(struct block_meta) + MIN_SPLIT_BYTES) {
                struct block_meta *split =
                    (struct block_meta *)((char *)(cur + 1) + req);
                split->size = cur->size - req - sizeof(struct block_meta);
                split->is_free = 1;
                split->prev = cur;
                split->next = cur->next;
                if (split->next) {
                    split->next->prev = split;
                }

                cur->size = req;
                cur->next = split;
            }
            cur->is_free = 0;
            spin_unlock_irqrestore(&heap_lock, flags);
            return (void *)(cur + 1);
        }
        cur = cur->next;
    }

    spin_unlock_irqrestore(&heap_lock, flags);
    return NULL;
}

void free(void *ptr) {
    if (!ptr) {
        return;
    }

    uint64_t flags = spin_lock_irqsave(&heap_lock);
    struct block_meta *block = (struct block_meta *)ptr - 1;
    block->is_free = 1;
    coalesce_block(block);
    spin_unlock_irqrestore(&heap_lock, flags);
}

void *calloc(unsigned long num, unsigned long size) {
    if (num != 0 && size > (~0UL) / num) {
        return NULL;
    }
    unsigned long total = num * size;
    void *ptr = malloc(total);
    if (ptr) {
        memset(ptr, 0, total);
    }
    return ptr;
}

void shrink_alloc(void *ptr, unsigned long new_size) {
    if (!ptr) {
        return;
    }

    unsigned long req = align_up(new_size == 0 ? 1UL : new_size, HEAP_ALIGN);
    uint64_t flags = spin_lock_irqsave(&heap_lock);
    struct block_meta *block = (struct block_meta *)ptr - 1;

    if (block->size > req + sizeof(struct block_meta) + SHRINK_MIN_GAP) {
        struct block_meta *rest = (struct block_meta *)((char *)(block + 1) + req);
        rest->size = block->size - req - sizeof(struct block_meta);
        rest->is_free = 1;
        rest->prev = block;
        rest->next = block->next;
        if (rest->next) {
            rest->next->prev = rest;
        }

        block->size = req;
        block->next = rest;
        coalesce_block(rest);
    }

    spin_unlock_irqrestore(&heap_lock, flags);
}
