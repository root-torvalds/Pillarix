#include "../kernel/kernel.h"
#include <stddef.h>
#include <stdint.h>

/*
 * Масштабируемый под SMP аллокатор ядра:
 *  1) Покадровый (per-CPU) кэш-магазин для малых выделений (<= 512 байт, 16 классов),
 *     защищенный per-CPU спинлоками, чтобы ядра редко брали глобальную блокировку кучи.
 *  2) Глобальные раздельные списки свободных блоков (44 корзины, 16Б..1ГБ+) с 64-битной картой
 *     для поиска непустой корзины за O(1) через __builtin_ctzll и слияния соседей за O(1)
 *     через phys_prev/phys_next.
 */

#define HEAP_ALIGN       16UL
#define MIN_SPLIT_BYTES  16UL
#define SHRINK_MIN_GAP   64UL
#define NUM_BINS         44
#define SMALL_CACHE_MAX  512UL
#define SMALL_CLASSES    16
#define MAG_CAP          16
#define MAG_BATCH        8

#define BLK_MAGIC_ALLOC  0xA110C0DEU
#define BLK_MAGIC_FREE   0xF2EEB10CU
#define BLK_MAGIC_CACHE  0xCAC4E001U

static inline unsigned long align_up(unsigned long n, unsigned long align) {
    return (n + align - 1UL) & ~(align - 1UL);
}

struct block_meta {
    unsigned long size;
    uint32_t state;
    uint32_t bin_idx;
    struct block_meta *phys_prev;
    struct block_meta *phys_next;
    struct block_meta *free_prev;
    struct block_meta *free_next;
};

typedef struct {
    spinlock_t lock;
    int count[SMALL_CLASSES];
    struct block_meta *items[SMALL_CLASSES][MAG_CAP];
} CpuMagazine;

static spinlock_t heap_lock = SPINLOCK_INIT;
struct block_meta *heap_start = NULL;
static struct block_meta *free_bins[NUM_BINS];
static uint64_t bin_bitmap = 0;
static CpuMagazine cpu_mags[MAX_CPUS];

/* Отображает выровненный размер (>= 16) в индекс корзины [0 .. NUM_BINS - 1] */
static inline int size_to_bin(unsigned long sz) {
    if (sz <= 256UL) {
        /* 16, 32, 48, ..., 256 -> корзины 0..15 */
        return (int)((sz - 16UL) >> 4);
    }
    /* Степени двойки + полушаги начиная с 256 -> корзины 16..43 */
    unsigned int msb = 63U - (unsigned int)__builtin_clzll((unsigned long long)sz);
    unsigned long half = 1UL << (msb - 1U);
    int sub = (sz & half) ? 1 : 0;
    int bin = 16 + ((int)(msb - 8U) * 2) + sub;
    if (bin >= NUM_BINS) {
        bin = NUM_BINS - 1;
    }
    return bin;
}

static inline int small_class_index(unsigned long req) {
    if (req <= 128UL) {
        /* 16, 32, 48, 64, 80, 96, 112, 128 -> 0..7 */
        return (int)((req - 16UL) >> 4);
    }
    if (req <= 256UL) {
        /* 144..256 -> 8..11 (шаг 32 Б) */
        return 8 + (int)((req - 129UL) >> 5);
    }
    if (req <= 512UL) {
        /* 272..512 -> 12..15 (шаг 64 Б) */
        return 12 + (int)((req - 257UL) >> 6);
    }
    return -1;
}

static inline unsigned long small_class_size(int cls) {
    if (cls < 8) {
        return (unsigned long)(cls + 1) * 16UL;
    }
    if (cls < 12) {
        return 128UL + (unsigned long)(cls - 7) * 32UL;
    }
    return 256UL + (unsigned long)(cls - 11) * 64UL;
}

static inline int current_cpu_safe(void) {
    int c = smp_current_cpu();
    if (c < 0 || c >= MAX_CPUS) {
        return 0;
    }
    return c;
}

static inline void bin_insert(struct block_meta *b) {
    int bin = size_to_bin(b->size);
    b->state = BLK_MAGIC_FREE;
    b->bin_idx = (uint32_t)bin;
    b->free_prev = NULL;
    b->free_next = free_bins[bin];
    if (free_bins[bin]) {
        free_bins[bin]->free_prev = b;
    }
    free_bins[bin] = b;
    bin_bitmap |= (1ULL << bin);
}

static inline void bin_remove(struct block_meta *b) {
    int bin = (int)b->bin_idx;
    if (b->free_prev) {
        b->free_prev->free_next = b->free_next;
    } else {
        free_bins[bin] = b->free_next;
    }
    if (b->free_next) {
        b->free_next->free_prev = b->free_prev;
    }
    b->free_prev = NULL;
    b->free_next = NULL;
    if (!free_bins[bin]) {
        bin_bitmap &= ~(1ULL << bin);
    }
}

/* Вызывать только с удержанным heap_lock */
static struct block_meta *coalesce_and_insert_locked(struct block_meta *block) {
    if (block->phys_next && block->phys_next->state == BLK_MAGIC_FREE) {
        struct block_meta *next = block->phys_next;
        bin_remove(next);
        block->size += sizeof(struct block_meta) + next->size;
        block->phys_next = next->phys_next;
        if (block->phys_next) {
            block->phys_next->phys_prev = block;
        }
    }

    if (block->phys_prev && block->phys_prev->state == BLK_MAGIC_FREE) {
        struct block_meta *prev = block->phys_prev;
        bin_remove(prev);
        prev->size += sizeof(struct block_meta) + block->size;
        prev->phys_next = block->phys_next;
        if (prev->phys_next) {
            prev->phys_next->phys_prev = prev;
        }
        block = prev;
    }

    bin_insert(block);
    return block;
}

/* Вызывать только с удержанным heap_lock */
static struct block_meta *global_alloc_locked(unsigned long req) {
    int min_bin = size_to_bin(req);
    uint64_t mask = bin_bitmap & (~0ULL << min_bin);
    if (!mask) {
        return NULL;
    }

    struct block_meta *chosen = NULL;
    int first_bin = __builtin_ctzll(mask);

    if (first_bin == min_bin) {
        /* Просматриваем точную корзину на небольшую глубину, иначе переходим к следующей */
        struct block_meta *cur = free_bins[first_bin];
        int steps = 0;
        while (cur && steps < 16) {
            if (cur->size >= req) {
                chosen = cur;
                break;
            }
            cur = cur->free_next;
            steps++;
        }
        if (!chosen) {
            uint64_t higher = mask & ~(1ULL << first_bin);
            if (!higher) {
                /* Досматриваем остаток first_bin, если более крупной корзины нет */
                while (cur) {
                    if (cur->size >= req) {
                        chosen = cur;
                        break;
                    }
                    cur = cur->free_next;
                }
            } else {
                int next_bin = __builtin_ctzll(higher);
                chosen = free_bins[next_bin];
            }
        }
    } else {
        chosen = free_bins[first_bin];
    }

    if (!chosen) {
        return NULL;
    }

    bin_remove(chosen);

    if (chosen->size >= req + sizeof(struct block_meta) + MIN_SPLIT_BYTES) {
        struct block_meta *split =
            (struct block_meta *)((char *)(chosen + 1) + req);
        split->size = chosen->size - req - sizeof(struct block_meta);
        split->phys_prev = chosen;
        split->phys_next = chosen->phys_next;
        if (split->phys_next) {
            split->phys_next->phys_prev = split;
        }
        chosen->size = req;
        chosen->phys_next = split;
        bin_insert(split);
    }

    chosen->state = BLK_MAGIC_ALLOC;
    return chosen;
}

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

    for (int i = 0; i < NUM_BINS; i++) {
        free_bins[i] = NULL;
    }
    bin_bitmap = 0;
    for (int c = 0; c < MAX_CPUS; c++) {
        cpu_mags[c].lock.locked = 0;
        for (int k = 0; k < SMALL_CLASSES; k++) {
            cpu_mags[c].count[k] = 0;
        }
    }

    heap_start = (struct block_meta *)aligned;
    heap_start->size = align_up(free_ram_size - lost - sizeof(struct block_meta), HEAP_ALIGN);
    if (heap_start->size > free_ram_size - lost - sizeof(struct block_meta)) {
        heap_start->size -= HEAP_ALIGN;
    }
    heap_start->phys_prev = NULL;
    heap_start->phys_next = NULL;
    heap_start->free_prev = NULL;
    heap_start->free_next = NULL;
    bin_insert(heap_start);

    spin_unlock_irqrestore(&heap_lock, flags);
}

void *malloc(unsigned long size) {
    unsigned long req = align_up(size == 0 ? 1UL : size, HEAP_ALIGN);

    if (req <= SMALL_CACHE_MAX) {
        int cls = small_class_index(req);
        if (cls >= 0) {
            unsigned long cls_sz = small_class_size(cls);
            int cpu = current_cpu_safe();
            CpuMagazine *mag = &cpu_mags[cpu];
            uint64_t mflags = spin_lock_irqsave(&mag->lock);
            if (mag->count[cls] > 0) {
                struct block_meta *b = mag->items[cls][--mag->count[cls]];
                b->state = BLK_MAGIC_ALLOC;
                spin_unlock_irqrestore(&mag->lock, mflags);
                return (void *)(b + 1);
            }
            spin_unlock_irqrestore(&mag->lock, mflags);

            /* Пакетное пополнение из глобальной раздельной кучи */
            struct block_meta *batch[MAG_BATCH];
            int got = 0;
            uint64_t hflags = spin_lock_irqsave(&heap_lock);
            for (int i = 0; i < MAG_BATCH; i++) {
                struct block_meta *b = global_alloc_locked(cls_sz);
                if (!b) break;
                batch[got++] = b;
            }
            spin_unlock_irqrestore(&heap_lock, hflags);

            if (got == 0) {
                return NULL;
            }

            struct block_meta *ret = batch[0];
            if (got > 1) {
                mflags = spin_lock_irqsave(&mag->lock);
                for (int i = 1; i < got; i++) {
                    if (mag->count[cls] < MAG_CAP) {
                        batch[i]->state = BLK_MAGIC_CACHE;
                        mag->items[cls][mag->count[cls]++] = batch[i];
                    } else {
                        uint64_t hf = spin_lock_irqsave(&heap_lock);
                        coalesce_and_insert_locked(batch[i]);
                        spin_unlock_irqrestore(&heap_lock, hf);
                    }
                }
                spin_unlock_irqrestore(&mag->lock, mflags);
            }
            ret->state = BLK_MAGIC_ALLOC;
            return (void *)(ret + 1);
        }
    }

    uint64_t flags = spin_lock_irqsave(&heap_lock);
    struct block_meta *blk = global_alloc_locked(req);
    spin_unlock_irqrestore(&heap_lock, flags);
    return blk ? (void *)(blk + 1) : NULL;
}

void free(void *ptr) {
    if (!ptr) {
        return;
    }

    struct block_meta *block = (struct block_meta *)ptr - 1;
    if (block->state != BLK_MAGIC_ALLOC) {
        return;
    }

    if (block->size <= SMALL_CACHE_MAX) {
        int cls = small_class_index(block->size);
        if (cls >= 0 && block->size == small_class_size(cls)) {
            int cpu = current_cpu_safe();
            CpuMagazine *mag = &cpu_mags[cpu];
            uint64_t mflags = spin_lock_irqsave(&mag->lock);
            if (mag->count[cls] < MAG_CAP) {
                block->state = BLK_MAGIC_CACHE;
                mag->items[cls][mag->count[cls]++] = block;
                spin_unlock_irqrestore(&mag->lock, mflags);
                return;
            }

            /* Сбрасываем половину кэш-магазина обратно в глобальную кучу */
            struct block_meta *flush[MAG_BATCH];
            int nflush = 0;
            while (nflush < MAG_BATCH && mag->count[cls] > 0) {
                flush[nflush++] = mag->items[cls][--mag->count[cls]];
            }
            block->state = BLK_MAGIC_CACHE;
            mag->items[cls][mag->count[cls]++] = block;
            spin_unlock_irqrestore(&mag->lock, mflags);

            uint64_t hflags = spin_lock_irqsave(&heap_lock);
            for (int i = 0; i < nflush; i++) {
                coalesce_and_insert_locked(flush[i]);
            }
            spin_unlock_irqrestore(&heap_lock, hflags);
            return;
        }
    }

    uint64_t flags = spin_lock_irqsave(&heap_lock);
    coalesce_and_insert_locked(block);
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

void shrink_alloc(void *ptr, unsigned long new_size);

void *realloc(void *ptr, unsigned long new_size) {
    if (!ptr) {
        return malloc(new_size);
    }
    if (new_size == 0) {
        free(ptr);
        return NULL;
    }

    struct block_meta *block = (struct block_meta *)ptr - 1;
    if (block->state != BLK_MAGIC_ALLOC) {
        return NULL;
    }

    unsigned long req = align_up(new_size, HEAP_ALIGN);
    if (req <= block->size) {
        shrink_alloc(ptr, new_size);
        return ptr;
    }

    /* Пробуем расширение на месте за счет следующего свободного физического соседа */
    uint64_t flags = spin_lock_irqsave(&heap_lock);
    if (block->phys_next && block->phys_next->state == BLK_MAGIC_FREE) {
        unsigned long combined = block->size + sizeof(struct block_meta) + block->phys_next->size;
        if (combined >= req) {
            struct block_meta *next = block->phys_next;
            bin_remove(next);
            block->phys_next = next->phys_next;
            if (block->phys_next) {
                block->phys_next->phys_prev = block;
            }
            block->size = combined;

            if (block->size >= req + sizeof(struct block_meta) + MIN_SPLIT_BYTES) {
                struct block_meta *split = (struct block_meta *)((char *)(block + 1) + req);
                split->size = block->size - req - sizeof(struct block_meta);
                split->phys_prev = block;
                split->phys_next = block->phys_next;
                if (split->phys_next) {
                    split->phys_next->phys_prev = split;
                }
                block->size = req;
                block->phys_next = split;
                coalesce_and_insert_locked(split);
            }
            spin_unlock_irqrestore(&heap_lock, flags);
            return ptr;
        }
    }
    unsigned long old_size = block->size;
    spin_unlock_irqrestore(&heap_lock, flags);

    void *new_ptr = malloc(new_size);
    if (!new_ptr) {
        return NULL;
    }
    memcpy(new_ptr, ptr, old_size < new_size ? old_size : new_size);
    free(ptr);
    return new_ptr;
}

void shrink_alloc(void *ptr, unsigned long new_size) {
    if (!ptr) {
        return;
    }

    unsigned long req = align_up(new_size == 0 ? 1UL : new_size, HEAP_ALIGN);
    uint64_t flags = spin_lock_irqsave(&heap_lock);
    struct block_meta *block = (struct block_meta *)ptr - 1;
    if (block->state != BLK_MAGIC_ALLOC) {
        spin_unlock_irqrestore(&heap_lock, flags);
        return;
    }

    if (block->size > req + sizeof(struct block_meta) + SHRINK_MIN_GAP) {
        struct block_meta *rest = (struct block_meta *)((char *)(block + 1) + req);
        rest->size = block->size - req - sizeof(struct block_meta);
        rest->phys_prev = block;
        rest->phys_next = block->phys_next;
        if (rest->phys_next) {
            rest->phys_next->phys_prev = rest;
        }

        block->size = req;
        block->phys_next = rest;
        coalesce_and_insert_locked(rest);
    }

    spin_unlock_irqrestore(&heap_lock, flags);
}
