#pragma once

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Единые коды ошибок Pillarix OS (совместимы с Linux x86_64 ABI).
 * Системные вызовы возвращают отрицательное значение: -EFAULT, -EINVAL и т.д. */

#ifndef EPERM
#define EPERM        1
#endif
#ifndef ENOENT
#define ENOENT       2
#endif
#ifndef ESRCH
#define ESRCH        3
#endif
#ifndef EINTR
#define EINTR        4
#endif
#ifndef EIO
#define EIO          5
#endif
#ifndef EBADF
#define EBADF        9
#endif
#ifndef ECHILD
#define ECHILD       10
#endif
#ifndef EAGAIN
#define EAGAIN       11
#endif
#ifndef ENOMEM
#define ENOMEM       12
#endif
#ifndef EACCES
#define EACCES       13
#endif
#ifndef EFAULT
#define EFAULT       14
#endif
#ifndef EEXIST
#define EEXIST       17
#endif
#ifndef ENOTDIR
#define ENOTDIR      20
#endif
#ifndef EISDIR
#define EISDIR       21
#endif
#ifndef EINVAL
#define EINVAL       22
#endif
#ifndef EMFILE
#define EMFILE       24
#endif
#ifndef ENOTTY
#define ENOTTY       25
#endif
#ifndef ENOSPC
#define ENOSPC       28
#endif
#ifndef EPIPE
#define EPIPE        32
#endif
#ifndef ERANGE
#define ERANGE       34
#endif
#ifndef ENOSYS
#define ENOSYS       38
#endif
#ifndef ENOTEMPTY
#define ENOTEMPTY    39
#endif
#ifndef ENOTSOCK
#define ENOTSOCK     88
#endif
#ifndef EOPNOTSUPP
#define EOPNOTSUPP   95
#endif
#ifndef EAFNOSUPPORT
#define EAFNOSUPPORT 97
#endif
#ifndef EADDRINUSE
#define EADDRINUSE   98
#endif
#ifndef EISCONN
#define EISCONN      106
#endif
#ifndef ENOTCONN
#define ENOTCONN     107
#endif
#ifndef ETIMEDOUT
#define ETIMEDOUT    110
#endif
#ifndef ECONNREFUSED
#define ECONNREFUSED 111
#endif

#define PX_ERR_CODE(e) (-(int64_t)(e))

#ifdef __cplusplus
}
#endif
