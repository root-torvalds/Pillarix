#pragma once
#include <stdint.h>

#define PX_AF_UNIX       1
#define PX_SOCK_STREAM   1
#define PX_SOCK_NONBLOCK 04000
#define PX_SOCK_CLOEXEC  02000000
#define PX_SOL_SOCKET    1
#define PX_SCM_RIGHTS    1
#define PX_MSG_DONTWAIT  0x40

#define PX_PROT_READ     1
#define PX_PROT_WRITE    2
#define PX_MAP_SHARED    0x01

#define PX_POLLIN        0x0001
#define PX_POLLOUT       0x0004
#define PX_POLLERR       0x0008
#define PX_POLLHUP       0x0010

typedef struct {
    uint64_t iov_base;
    uint64_t iov_len;
} PxIoVec;

typedef struct {
    uint64_t msg_name;
    uint32_t msg_namelen;
    uint32_t __pad1;
    uint64_t msg_iov;
    uint64_t msg_iovlen;
    uint64_t msg_control;
    uint64_t msg_controllen;
    int32_t  msg_flags;
    int32_t  __pad2;
} PxMsgHdr;

typedef struct {
    uint64_t cmsg_len;
    int32_t  cmsg_level;
    int32_t  cmsg_type;
} PxCMsgHdr;

typedef struct {
    uint16_t sun_family;
    char     sun_path[108];
} PxSockAddrUn;

typedef struct {
    int32_t fd;
    int16_t events;
    int16_t revents;
} PxPollFd;

typedef struct {
    uint64_t st_dev, st_ino, st_nlink;
    uint32_t st_mode, st_uid, st_gid, __pad0;
    uint64_t st_rdev;
    int64_t  st_size, st_blksize, st_blocks;
    int64_t  st_atime, st_atime_nsec;
    int64_t  st_mtime, st_mtime_nsec;
    int64_t  st_ctime, st_ctime_nsec;
    int64_t  __unused[3];
} PxStat;

static inline int64_t px_linux_syscall6(uint64_t n, uint64_t a1, uint64_t a2, uint64_t a3,
                                        uint64_t a4, uint64_t a5, uint64_t a6) {
    int64_t ret;
    register uint64_t r10 __asm__("r10") = a4;
    register uint64_t r8  __asm__("r8")  = a5;
    register uint64_t r9  __asm__("r9")  = a6;
    __asm__ volatile("syscall"
        : "=a"(ret)
        : "a"(n), "D"(a1), "S"(a2), "d"(a3), "r"(r10), "r"(r8), "r"(r9)
        : "rcx", "r11", "memory");
    return ret;
}

static inline int px_close(int fd) {
    return (int)px_linux_syscall6(3, (uint64_t)fd, 0, 0, 0, 0, 0);
}

static inline int px_fstat(int fd, PxStat* st) {
    return (int)px_linux_syscall6(5, (uint64_t)fd, (uint64_t)st, 0, 0, 0, 0);
}

static inline int px_poll(PxPollFd* fds, uint64_t nfds, int timeout_ms) {
    return (int)px_linux_syscall6(7, (uint64_t)fds, nfds, (uint64_t)(int64_t)timeout_ms, 0, 0, 0);
}

static inline void* px_mmap(void* addr, uint64_t len, int prot, int flags, int fd, uint64_t off) {
    int64_t r = px_linux_syscall6(9, (uint64_t)addr, len, (uint64_t)prot, (uint64_t)flags,
                                  (uint64_t)(int64_t)fd, off);
    if (r < 0 && r > -4096) return (void*)0;
    return (void*)r;
}

static inline int px_munmap(void* addr, uint64_t len) {
    return (int)px_linux_syscall6(11, (uint64_t)addr, len, 0, 0, 0, 0);
}

static inline int px_socket(int domain, int type, int proto) {
    return (int)px_linux_syscall6(41, (uint64_t)domain, (uint64_t)type, (uint64_t)proto, 0, 0, 0);
}

static inline int px_bind(int fd, const void* addr, uint64_t addrlen) {
    return (int)px_linux_syscall6(49, (uint64_t)fd, (uint64_t)addr, addrlen, 0, 0, 0);
}

static inline int px_listen(int fd, int backlog) {
    return (int)px_linux_syscall6(50, (uint64_t)fd, (uint64_t)backlog, 0, 0, 0, 0);
}

static inline int px_accept4(int fd, void* addr, uint32_t* addrlen, int flags) {
    return (int)px_linux_syscall6(288, (uint64_t)fd, (uint64_t)addr, (uint64_t)addrlen,
                                  (uint64_t)flags, 0, 0);
}

static inline int64_t px_sendmsg(int fd, const PxMsgHdr* msg, int flags) {
    return px_linux_syscall6(46, (uint64_t)fd, (uint64_t)msg, (uint64_t)flags, 0, 0, 0);
}

static inline int64_t px_recvmsg(int fd, PxMsgHdr* msg, int flags) {
    return px_linux_syscall6(47, (uint64_t)fd, (uint64_t)msg, (uint64_t)flags, 0, 0, 0);
}
