#pragma once
#include <stdint.h>
#include <stddef.h>

/* =========================================================================
 * Pillarix User-Space POSIX ABI (x86-64 syscall -> Ring 0 posix.rs)
 * ========================================================================= */

static int px_errno = 0;

static inline int64_t _px_ret(int64_t r) {
    if (r < 0 && r >= -4095) {
        px_errno = (int)(-r);
        return -1;
    }
    return r;
}

static inline int64_t _syscall6(uint64_t n, uint64_t a1, uint64_t a2, uint64_t a3,
                                uint64_t a4, uint64_t a5, uint64_t a6) {
    int64_t ret;
    register uint64_t r10 __asm__("r10") = a4;
    register uint64_t r8  __asm__("r8")  = a5;
    register uint64_t r9  __asm__("r9")  = a6;
    __asm__ volatile("syscall"
        : "=a"(ret)
        : "a"(n), "D"(a1), "S"(a2), "d"(a3), "r"(r10), "r"(r8), "r"(r9)
        : "rcx", "r11", "memory");
    return _px_ret(ret);
}

#define _sc0(n)                   _syscall6((n),0,0,0,0,0,0)
#define _sc1(n,a)                 _syscall6((n),(uint64_t)(a),0,0,0,0,0)
#define _sc2(n,a,b)               _syscall6((n),(uint64_t)(a),(uint64_t)(b),0,0,0,0)
#define _sc3(n,a,b,c)             _syscall6((n),(uint64_t)(a),(uint64_t)(b),(uint64_t)(c),0,0,0)
#define _sc4(n,a,b,c,d)           _syscall6((n),(uint64_t)(a),(uint64_t)(b),(uint64_t)(c),(uint64_t)(d),0,0)
#define _sc5(n,a,b,c,d,e)         _syscall6((n),(uint64_t)(a),(uint64_t)(b),(uint64_t)(c),(uint64_t)(d),(uint64_t)(e),0)
#define _sc6(n,a,b,c,d,e,f)       _syscall6((n),(uint64_t)(a),(uint64_t)(b),(uint64_t)(c),(uint64_t)(d),(uint64_t)(e),(uint64_t)(f))

/* Open flags */
#define O_RDONLY    0
#define O_WRONLY    1
#define O_RDWR      2
#define O_CREAT     0100
#define O_EXCL      0200
#define O_NOCTTY    0400
#define O_TRUNC     01000
#define O_APPEND    02000
#define O_NONBLOCK  04000
#define O_DIRECTORY 0200000
#define O_CLOEXEC   02000000
#define AT_FDCWD    (-100)
#define AT_REMOVEDIR 0x200

/* Seek */
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

/* fcntl */
#define F_DUPFD         0
#define F_GETFD         1
#define F_SETFD         2
#define F_GETFL         3
#define F_SETFL         4
#define F_DUPFD_CLOEXEC 1030
#define FD_CLOEXEC      1

/* ioctl / termios */
#define TCGETS      0x5401
#define TCSETS      0x5402
#define TCSETSW     0x5403
#define TCSETSF     0x5404
#define TIOCGPGRP   0x540F
#define TIOCSPGRP   0x5410
#define TIOCGWINSZ  0x5413
#define TIOCSWINSZ  0x5414
#define FIONREAD    0x541B
#define TIOCGPTN    0x80045430u
#define TIOCSPTLCK  0x40045431u

#define TCSANOW   0
#define TCSADRAIN 1
#define TCSAFLUSH 2

#define ICANON 0x0002
#define ECHO   0x0008
#define ISIG   0x0001

/* poll */
#define POLLIN   0x0001
#define POLLOUT  0x0004
#define POLLERR  0x0008
#define POLLHUP  0x0010
#define POLLNVAL 0x0020

/* mmap */
#define PROT_READ   0x1
#define PROT_WRITE  0x2
#define PROT_EXEC   0x4
#define MAP_SHARED  0x01
#define MAP_PRIVATE 0x02
#define MAP_ANONYMOUS 0x20
#define MAP_FAILED  ((void*)(-1))

/* signals */
#define SIGHUP  1
#define SIGINT  2
#define SIGQUIT 3
#define SIGKILL 9
#define SIGPIPE 13
#define SIGTERM 15
#define SIGCHLD 17
#define SIGCONT 18
#define SIGSTOP 19
#define SIGTSTP 20

/* clock */
#define CLOCK_REALTIME  0
#define CLOCK_MONOTONIC 1

struct px_iovec { void* iov_base; size_t iov_len; };
struct px_pollfd { int fd; short events; short revents; };
struct px_timespec { int64_t tv_sec; int64_t tv_nsec; };
struct px_timeval { int64_t tv_sec; int64_t tv_usec; };

struct px_winsize {
    uint16_t ws_row;
    uint16_t ws_col;
    uint16_t ws_xpixel;
    uint16_t ws_ypixel;
};

struct px_termios {
    uint32_t c_iflag;
    uint32_t c_oflag;
    uint32_t c_cflag;
    uint32_t c_lflag;
    uint8_t  c_line;
    uint8_t  c_cc[32];
};

struct px_stat {
    uint64_t st_dev, st_ino, st_nlink;
    uint32_t st_mode, st_uid, st_gid, __pad0;
    uint64_t st_rdev;
    int64_t  st_size, st_blksize, st_blocks;
    int64_t  st_atime, st_atime_nsec;
    int64_t  st_mtime, st_mtime_nsec;
    int64_t  st_ctime, st_ctime_nsec;
    int64_t  __unused[3];
};

struct px_utsname {
    char sysname[65], nodename[65], release[65], version[65], machine[65], domainname[65];
};

struct px_dirent64 {
    uint64_t d_ino;
    int64_t  d_off;
    uint16_t d_reclen;
    uint8_t  d_type;
    char     d_name[1];
} __attribute__((packed));

struct px_sysinfo {
    int64_t  uptime;
    uint64_t loads[3];
    uint64_t totalram, freeram, sharedram, bufferram, totalswap, freeswap;
    uint16_t procs, pad;
    uint64_t totalhigh, freehigh;
    uint32_t mem_unit;
};

struct px_sigaction {
    uint64_t sa_handler, sa_flags, sa_restorer, sa_mask;
};

/* ---- 1. File & Directory I/O ---- */
static inline int64_t px_read(int fd, void* buf, size_t n) { return _sc3(0, fd, buf, n); }
static inline int64_t px_write(int fd, const void* buf, size_t n) { return _sc3(1, fd, buf, n); }
static inline int     px_open(const char* path, int flags, int mode) { (void)mode; return (int)_sc2(2, path, flags); }
static inline int     px_openat(int dirfd, const char* path, int flags) { return (int)_sc3(257, dirfd, path, flags); }
static inline int     px_close(int fd) { return (int)_sc1(3, fd); }
static inline int     px_creat(const char* path, int mode) { (void)mode; return (int)_sc1(85, path); }
static inline int64_t px_lseek(int fd, int64_t off, int whence) { return _sc3(8, fd, off, whence); }
static inline int64_t px_pread(int fd, void* buf, size_t n, int64_t off) { return _sc4(17, fd, buf, n, off); }
static inline int64_t px_pwrite(int fd, const void* buf, size_t n, int64_t off) { return _sc4(18, fd, buf, n, off); }
static inline int64_t px_readv(int fd, const struct px_iovec* iov, int cnt) { return _sc3(19, fd, iov, cnt); }
static inline int64_t px_writev(int fd, const struct px_iovec* iov, int cnt) { return _sc3(20, fd, iov, cnt); }
static inline int     px_stat(const char* path, struct px_stat* st) { return (int)_sc2(4, path, st); }
static inline int     px_fstat(int fd, struct px_stat* st) { return (int)_sc2(5, fd, st); }
static inline int     px_lstat(const char* path, struct px_stat* st) { return (int)_sc2(6, path, st); }
static inline int     px_fstatat(int dirfd, const char* path, struct px_stat* st) { return (int)_sc3(262, dirfd, path, st); }
static inline int     px_access(const char* path, int mode) { return (int)_sc2(21, path, mode); }
static inline int     px_faccessat(int dirfd, const char* path, int mode) { return (int)_sc3(269, dirfd, path, mode); }
static inline int     px_dup(int fd) { return (int)_sc1(32, fd); }
static inline int     px_dup2(int oldfd, int newfd) { return (int)_sc2(33, oldfd, newfd); }
static inline int     px_dup3(int oldfd, int newfd, int flags) { return (int)_sc3(292, oldfd, newfd, flags); }
static inline int     px_pipe(int fds[2]) { return (int)_sc1(22, fds); }
static inline int     px_pipe2(int fds[2], int flags) { return (int)_sc2(293, fds, flags); }
static inline int     px_fcntl(int fd, int cmd, uint64_t arg) { return (int)_sc3(72, fd, cmd, arg); }
static inline int     px_ioctl(int fd, uint64_t req, void* arg) { return (int)_sc3(16, fd, req, arg); }
static inline int     px_poll(struct px_pollfd* fds, uint64_t nfds, int timeout_ms) { return (int)_sc3(7, fds, nfds, timeout_ms); }
static inline int     px_select(int nfds, uint64_t* r, uint64_t* w) { return (int)_sc3(23, nfds, r, w); }
static inline int     px_fsync(int fd) { return (int)_sc1(74, fd); }
static inline int     px_fdatasync(int fd) { return (int)_sc1(75, fd); }
static inline int     px_truncate(const char* path, int64_t len) { return (int)_sc2(76, path, len); }
static inline int     px_ftruncate(int fd, int64_t len) { return (int)_sc2(77, fd, len); }
static inline int     px_mkdir(const char* path, int mode) { (void)mode; return (int)_sc1(83, path); }
static inline int     px_mkdirat(int dirfd, const char* path) { return (int)_sc2(258, dirfd, path); }
static inline int     px_rmdir(const char* path) { return (int)_sc1(84, path); }
static inline int     px_unlink(const char* path) { return (int)_sc1(87, path); }
static inline int     px_unlinkat(int dirfd, const char* path, int flags) { return (int)_sc3(263, dirfd, path, flags); }
static inline int     px_rename(const char* o, const char* n) { return (int)_sc2(82, o, n); }
static inline int     px_renameat(int od, const char* o, int nd, const char* n) { return (int)_sc4(264, od, o, nd, n); }
static inline char*   px_getcwd(char* buf, size_t sz) { int64_t r = _sc2(79, buf, sz); return r < 0 ? 0 : (char*)r; }
static inline int     px_chdir(const char* path) { return (int)_sc1(80, path); }
static inline int     px_fchdir(int fd) { return (int)_sc1(81, fd); }
static inline int64_t px_getdents64(int fd, void* buf, size_t sz) { return _sc3(217, fd, buf, sz); }
static inline int     px_umask(int mask) { return (int)_sc1(95, mask); }
static inline void    px_sync(void) { (void)_sc0(162); }

/* ---- 2. PTY / Terminal helpers ---- */
static inline int px_posix_openpt(int flags) { return px_open("/dev/ptmx", flags, 0); }
static inline int px_grantpt(int fd) { (void)fd; return 0; }
static inline int px_unlockpt(int fd) { int u = 0; return px_ioctl(fd, TIOCSPTLCK, &u); }
static inline int px_ptsname(int fd, char* out, size_t max) {
    uint32_t idx = 0;
    if (px_ioctl(fd, TIOCGPTN, &idx) < 0 || max < 14) return -1;
    const char* p = "/dev/pts/";
    size_t i = 0;
    while (p[i]) { out[i] = p[i]; i++; }
    if (idx >= 10) out[i++] = (char)('0' + (idx / 10));
    out[i++] = (char)('0' + (idx % 10));
    out[i] = '\0';
    return 0;
}
static inline int px_tcgetattr(int fd, struct px_termios* t) { return px_ioctl(fd, TCGETS, t); }
static inline int px_tcsetattr(int fd, int act, const struct px_termios* t) {
    uint64_t req = (act == TCSADRAIN) ? TCSETSW : (act == TCSAFLUSH ? TCSETSF : TCSETS);
    return px_ioctl(fd, req, (void*)t);
}

/* ---- 3. Memory ---- */
static inline void*   px_mmap(void* addr, size_t len, int prot, int flags, int fd, int64_t off) {
    int64_t r = _sc6(9, addr, len, prot, flags, fd, off);
    return r < 0 ? MAP_FAILED : (void*)r;
}
static inline int     px_munmap(void* addr, size_t len) { return (int)_sc2(11, addr, len); }
static inline int     px_mprotect(void* addr, size_t len, int prot) { return (int)_sc3(10, addr, len, prot); }
static inline void*   px_brk(void* addr) { return (void*)_sc1(12, addr); }
static inline void*   px_sbrk(int64_t inc) {
    uint64_t cur = (uint64_t)_sc1(12, 0);
    if (inc == 0) return (void*)cur;
    uint64_t next = (uint64_t)_sc1(12, cur + (uint64_t)inc);
    return (next == cur + (uint64_t)inc) ? (void*)cur : MAP_FAILED;
}

/* ---- 4. Processes, Signals & Time ---- */
static inline void    px_exit(int code) { _sc1(60, code); for (;;) {} }
static inline void    px_exit_group(int code) { _sc1(231, code); for (;;) {} }
static inline int     px_getpid(void) { return (int)_sc0(39); }
static inline int     px_getppid(void) { return (int)_sc0(110); }
static inline int     px_gettid(void) { return (int)_sc0(186); }
static inline int     px_getuid(void) { return (int)_sc0(102); }
static inline int     px_geteuid(void) { return (int)_sc0(107); }
static inline int     px_getgid(void) { return (int)_sc0(104); }
static inline int     px_getegid(void) { return (int)_sc0(108); }
static inline int     px_setuid(int u) { return (int)_sc1(105, u); }
static inline int     px_setgid(int g) { return (int)_sc1(106, g); }
static inline int     px_setsid(void) { return (int)_sc0(112); }
static inline int     px_getsid(int pid) { return (int)_sc1(124, pid); }
static inline int     px_setpgid(int pid, int pgid) { return (int)_sc2(109, pid, pgid); }
static inline int     px_getpgid(int pid) { return (int)_sc1(121, pid); }
static inline int     px_kill(int pid, int sig) { return (int)_sc2(62, pid, sig); }
static inline int     px_waitpid(int pid, int* status, int opts) { return (int)_sc4(61, pid, status, opts, 0); }
static inline int     px_sigaction(int sig, const struct px_sigaction* act, struct px_sigaction* old) {
    return (int)_sc4(13, sig, act, old, 8);
}
static inline int     px_sched_yield(void) { return (int)_sc0(24); }
static inline int     px_nanosleep(const struct px_timespec* req, struct px_timespec* rem) {
    return (int)_sc2(35, req, rem);
}
static inline int     px_usleep(uint64_t usec) {
    struct px_timespec ts = { (int64_t)(usec / 1000000), (int64_t)((usec % 1000000) * 1000) };
    return px_nanosleep(&ts, 0);
}
static inline int     px_clock_gettime(int clk, struct px_timespec* ts) { return (int)_sc2(228, clk, ts); }
static inline int     px_gettimeofday(struct px_timeval* tv) { return (int)_sc2(96, tv, 0); }
static inline int64_t px_time(int64_t* t) { return _sc1(201, t); }
static inline int     px_uname(struct px_utsname* u) { return (int)_sc1(63, u); }
static inline int     px_sysinfo(struct px_sysinfo* si) { return (int)_sc1(99, si); }
static inline int64_t px_getrandom(void* buf, size_t len, unsigned flags) { return _sc3(318, buf, len, flags); }
static inline int     px_socketpair(int dom, int type, int proto, int sv[2]) { return (int)_sc4(53, dom, type, proto, sv); }

/* ---- 5. memfd & AF_UNIX Sockets ---- */
#define AF_UNIX       1
#define SOCK_STREAM   1
#define SOCK_NONBLOCK 04000
#define SOCK_CLOEXEC  02000000
#define SOL_SOCKET    1
#define SCM_RIGHTS    1

struct px_sockaddr_un {
    uint16_t sun_family;
    char     sun_path[108];
};

struct px_msghdr {
    void*           msg_name;
    uint32_t        msg_namelen;
    uint32_t        __pad1;
    struct px_iovec* msg_iov;
    size_t          msg_iovlen;
    void*           msg_control;
    size_t          msg_controllen;
    int             msg_flags;
    int             __pad2;
};

struct px_cmsghdr {
    size_t cmsg_len;
    int    cmsg_level;
    int    cmsg_type;
};

static inline int px_memfd_create(const char* name, unsigned int flags) { return (int)_sc2(319, name, flags); }
static inline int px_socket(int dom, int type, int proto) { return (int)_sc3(41, dom, type, proto); }
static inline int px_connect(int fd, const void* addr, uint32_t len) { return (int)_sc3(42, fd, addr, len); }
static inline int px_accept(int fd, void* addr, uint32_t* len) { return (int)_sc3(43, fd, addr, len); }
static inline int px_accept4(int fd, void* addr, uint32_t* len, int flags) { return (int)_sc4(288, fd, addr, len, flags); }
static inline int64_t px_sendmsg(int fd, const struct px_msghdr* msg, int flags) { return _sc3(46, fd, msg, flags); }
static inline int64_t px_recvmsg(int fd, struct px_msghdr* msg, int flags) { return _sc3(47, fd, msg, flags); }
static inline int px_shutdown(int fd, int how) { return (int)_sc2(48, fd, how); }
static inline int px_bind(int fd, const void* addr, uint32_t len) { return (int)_sc3(49, fd, addr, len); }
static inline int px_listen(int fd, int backlog) { return (int)_sc2(50, fd, backlog); }
static inline int px_fork(void) { return (int)_sc0(57); }
static inline int px_vfork(void) { return (int)_sc0(58); }
