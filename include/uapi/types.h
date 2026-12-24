#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint8_t  px_u8;
typedef uint16_t px_u16;
typedef uint32_t px_u32;
typedef uint64_t px_u64;

typedef int8_t   px_i8;
typedef int16_t  px_i16;
typedef int32_t  px_i32;
typedef int64_t  px_i64;

typedef uint64_t px_size_t;
typedef int64_t  px_ssize_t;
typedef int64_t  px_off_t;
typedef uint64_t px_addr_t;
typedef int32_t  px_handle_t;

#if defined(__cplusplus)
#define PX_STATIC_ASSERT(cond, msg) static_assert(cond, msg)
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
#define PX_STATIC_ASSERT(cond, msg) _Static_assert(cond, msg)
#else
#define PX_STATIC_ASSERT(cond, msg)
#endif

#define PX_UAPI_VERSION_MAJOR 1u
#define PX_UAPI_VERSION_MINOR 0u

#ifdef __cplusplus
}
#endif
