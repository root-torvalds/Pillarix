#pragma once

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PX_PAGE_SIZE 4096u

/* Флаги защиты памяти (совместимы с POSIX) */
#define PX_PROT_NONE  0x0u
#define PX_PROT_READ  0x1u
#define PX_PROT_WRITE 0x2u
#define PX_PROT_EXEC  0x4u

/* Флаги mmap / mremap (совместимы с Linux x86_64) */
#define PX_MAP_SHARED    0x01ULL
#define PX_MAP_PRIVATE   0x02ULL
#define PX_MAP_FIXED     0x10ULL
#define PX_MAP_ANONYMOUS 0x20ULL

#define PX_MREMAP_MAYMOVE 1ULL
#define PX_MREMAP_FIXED   2ULL

/* Параметры и флаги разделяемой памяти (SHM) */
#define PX_SHM_FLAG_PUBLIC 1ULL
#define PX_SHM_MAX_SLOTS   64u
#define PX_SHM_MAX_SIZE    (16u * 1024u * 1024u)

typedef struct {
    int32_t  id;
    uint32_t flags;
    uint64_t size;
    uint64_t generation;
} px_shm_desc_t;

PX_STATIC_ASSERT(sizeof(px_shm_desc_t) == 24, "px_shm_desc_t must be 24 bytes");

#ifdef __cplusplus
}
#endif
