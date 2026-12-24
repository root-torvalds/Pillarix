pub(in crate::posix) const INITIAL_FDS: usize = 32;
pub(in crate::posix) const DEFAULT_NOFILE_SOFT: u64 = 1024;
pub(in crate::posix) const DEFAULT_NOFILE_HARD: u64 = 4096;
pub(in crate::posix) const MAX_PATH: usize = 256;
pub(in crate::posix) const FILE_IO_BUF: usize = 16 * 1024 * 1024;
pub(in crate::posix) const PIPE_BUF_SIZE: usize = 4096;
pub(in crate::posix) const MAP_SHARED: u64 = 0x01;
pub(in crate::posix) const MAP_FIXED: u64 = 0x10;
pub(in crate::posix) const MAP_ANONYMOUS: u64 = 0x20;
pub(in crate::posix) const MREMAP_MAYMOVE: u64 = 1;
pub(in crate::posix) const MREMAP_FIXED: u64 = 2;
pub(in crate::posix) const EFD_SEMAPHORE: u64 = 1;
pub(in crate::posix) const PTY_BUF_SIZE: usize = 4096;
pub(in crate::posix) const MEMFD_MAX_SIZE: usize = 32 * 1024 * 1024;
pub(in crate::posix) const UNIX_BUF_SIZE: usize = 4096;
pub(in crate::posix) const UNIX_MAX_PENDING: usize = 8;
pub(in crate::posix) const UNIX_MAX_PASS_FDS: usize = 8;
pub(in crate::posix) const MAX_SIGNALS: usize = 32;

// Коды ошибок Linux (возвращаются со знаком минус)
pub(in crate::posix) const EPERM: i64 = 1;
pub(in crate::posix) const ENOENT: i64 = 2;
pub(in crate::posix) const ESRCH: i64 = 3;
pub(in crate::posix) const EINTR: i64 = 4;
pub(in crate::posix) const EIO: i64 = 5;
pub(in crate::posix) const EBADF: i64 = 9;
pub(in crate::posix) const ECHILD: i64 = 10;
pub(in crate::posix) const EAGAIN: i64 = 11;
pub(in crate::posix) const ENOMEM: i64 = 12;
pub(in crate::posix) const EACCES: i64 = 13;
pub(in crate::posix) const EFAULT: i64 = 14;
pub(in crate::posix) const EEXIST: i64 = 17;
pub(in crate::posix) const ENOTDIR: i64 = 20;
pub(in crate::posix) const EISDIR: i64 = 21;
pub(in crate::posix) const EINVAL: i64 = 22;
pub(in crate::posix) const EMFILE: i64 = 24;
pub(in crate::posix) const ENOTTY: i64 = 25;
pub(in crate::posix) const EPIPE: i64 = 32;
pub(in crate::posix) const ERANGE: i64 = 34;
pub(in crate::posix) const ENOSYS: i64 = 38;
pub(in crate::posix) const ENOTEMPTY: i64 = 39;
pub(in crate::posix) const ENOTSOCK: i64 = 88;
pub(in crate::posix) const EOPNOTSUPP: i64 = 95;
pub(in crate::posix) const EAFNOSUPPORT: i64 = 97;
pub(in crate::posix) const EADDRINUSE: i64 = 98;
pub(in crate::posix) const EISCONN: i64 = 106;
pub(in crate::posix) const ENOTCONN: i64 = 107;
pub(in crate::posix) const ETIMEDOUT: i64 = 110;
pub(in crate::posix) const ECONNREFUSED: i64 = 111;

// Константы AF_UNIX и сокетов
pub(in crate::posix) const AF_UNIX: u64 = 1;
pub(in crate::posix) const SOCK_STREAM: u64 = 1;
pub(in crate::posix) const SOCK_NONBLOCK: u64 = 0o4000;
pub(in crate::posix) const SOCK_CLOEXEC: u64 = 0o2000000;
pub(in crate::posix) const SOL_SOCKET: i32 = 1;
pub(in crate::posix) const SCM_RIGHTS: i32 = 1;

// Флаги open
pub(in crate::posix) const O_ACCMODE: u64 = 3;
pub(in crate::posix) const O_RDONLY: u64 = 0;
pub(in crate::posix) const O_WRONLY: u64 = 1;
pub(in crate::posix) const O_RDWR: u64 = 2;
pub(in crate::posix) const O_CREAT: u64 = 0o100;
pub(in crate::posix) const O_EXCL: u64 = 0o200;
pub(in crate::posix) const O_TRUNC: u64 = 0o1000;
pub(in crate::posix) const O_APPEND: u64 = 0o2000;
pub(in crate::posix) const O_NONBLOCK: u64 = 0o4000;
pub(in crate::posix) const O_DIRECTORY: u64 = 0o200000;
pub(in crate::posix) const O_CLOEXEC: u64 = 0o2000000;

pub(in crate::posix) const AT_FDCWD: i64 = -100;
pub(in crate::posix) const AT_REMOVEDIR: u64 = 0x200;

// Режимы смещения lseek
pub(in crate::posix) const SEEK_SET: i64 = 0;
pub(in crate::posix) const SEEK_CUR: i64 = 1;
pub(in crate::posix) const SEEK_END: i64 = 2;

// Команды fcntl
pub(in crate::posix) const F_DUPFD: u64 = 0;
pub(in crate::posix) const F_GETFD: u64 = 1;
pub(in crate::posix) const F_SETFD: u64 = 2;
pub(in crate::posix) const F_GETFL: u64 = 3;
pub(in crate::posix) const F_SETFL: u64 = 4;
pub(in crate::posix) const F_DUPFD_CLOEXEC: u64 = 1030;
pub(in crate::posix) const FD_CLOEXEC: u32 = 1;

// Константы arch_prctl
pub(in crate::posix) const ARCH_SET_FS: u64 = 0x1002;
pub(in crate::posix) const ARCH_GET_FS: u64 = 0x1003;

// Команды ioctl
pub(in crate::posix) const TCGETS: u64 = 0x5401;
pub(in crate::posix) const TCSETS: u64 = 0x5402;
pub(in crate::posix) const TCSETSW: u64 = 0x5403;
pub(in crate::posix) const TCSETSF: u64 = 0x5404;
pub(in crate::posix) const TIOCGPGRP: u64 = 0x540F;
pub(in crate::posix) const TIOCSPGRP: u64 = 0x5410;
pub(in crate::posix) const TIOCGWINSZ: u64 = 0x5413;
pub(in crate::posix) const TIOCSWINSZ: u64 = 0x5414;
pub(in crate::posix) const FIONREAD: u64 = 0x541B;
pub(in crate::posix) const TIOCGPTN: u64 = 0x80045430;
pub(in crate::posix) const TIOCSPTLCK: u64 = 0x40045431;

// События poll
pub(in crate::posix) const POLLIN: i16 = 0x0001;
pub(in crate::posix) const POLLOUT: i16 = 0x0004;
pub(in crate::posix) const POLLERR: i16 = 0x0008;
pub(in crate::posix) const POLLHUP: i16 = 0x0010;
pub(in crate::posix) const POLLNVAL: i16 = 0x0020;

// Операции futex
pub(in crate::posix) const FUTEX_WAIT: u64 = 0;
pub(in crate::posix) const FUTEX_WAKE: u64 = 1;
pub(in crate::posix) const FUTEX_REQUEUE: u64 = 3;
pub(in crate::posix) const FUTEX_CMP_REQUEUE: u64 = 4;
pub(in crate::posix) const FUTEX_WAKE_OP: u64 = 5;
pub(in crate::posix) const FUTEX_WAIT_BITSET: u64 = 9;
pub(in crate::posix) const FUTEX_WAKE_BITSET: u64 = 10;
pub(in crate::posix) const FUTEX_PRIVATE_FLAG: u64 = 128;

// Флаги clone
pub(in crate::posix) const CLONE_VM: u64 = 0x0000_0100;
pub(in crate::posix) const CLONE_THREAD: u64 = 0x0001_0000;
pub(in crate::posix) const CLONE_SETTLS: u64 = 0x0008_0000;
pub(in crate::posix) const CLONE_PARENT_SETTID: u64 = 0x0010_0000;
pub(in crate::posix) const CLONE_CHILD_CLEARTID: u64 = 0x0020_0000;
pub(in crate::posix) const CLONE_CHILD_SETTID: u64 = 0x0100_0000;

