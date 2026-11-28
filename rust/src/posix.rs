use core::mem::size_of;

use crate::ext4;
use crate::ext4::types::Ext4DirItem;
use crate::ffi::{
    kbd_wait_char, px_spawn, px_wait, sched_block_current, sched_block_current_until,
    sched_clone_user_thread, sched_current_exe_path, sched_current_heap_bounds,
    sched_current_tgid, sched_current_tid, sched_current_user_bounds, sched_exit_current,
    sched_exit_group, sched_get_current_fs_base, sched_get_total_ticks,
    sched_prepare_block_current, sched_set_current_fs_base, sched_wake_task, sched_yield,
    smp_cpu_count, user_ptr_ok,
};
use crate::sync::IrqSpinlock;
use crate::syscall::sys_write;

const MAX_TASKS: usize = 32;
const MAX_FDS: usize = 32;
const MAX_PATH: usize = 256;
const FILE_IO_BUF: usize = 2 * 1024 * 1024;
const MAX_PIPES: usize = 16;
const PIPE_BUF_SIZE: usize = 4096;
const MAX_EVENTFDS: usize = 16;
const MAX_VM_REGIONS: usize = 128;
const MAP_FIXED: u64 = 0x10;
const MAP_ANONYMOUS: u64 = 0x20;
const EFD_SEMAPHORE: u64 = 1;
const MAX_PTYS: usize = 8;
const PTY_BUF_SIZE: usize = 4096;
const MAX_SIGNALS: usize = 32;

// Linux errno (возвращаются со знаком минус)
const EPERM: i64 = 1;
const ENOENT: i64 = 2;
const ESRCH: i64 = 3;
const EINTR: i64 = 4;
const EIO: i64 = 5;
const EBADF: i64 = 9;
const ECHILD: i64 = 10;
const EAGAIN: i64 = 11;
const ENOMEM: i64 = 12;
const EACCES: i64 = 13;
const EFAULT: i64 = 14;
const EEXIST: i64 = 17;
const ENOTDIR: i64 = 20;
const EISDIR: i64 = 21;
const EINVAL: i64 = 22;
const EMFILE: i64 = 24;
const ENOTTY: i64 = 25;
const EPIPE: i64 = 32;
const ERANGE: i64 = 34;
const ENOSYS: i64 = 38;
const ENOTEMPTY: i64 = 39;
const ETIMEDOUT: i64 = 110;

// open flags
const O_ACCMODE: u64 = 3;
const O_RDONLY: u64 = 0;
const O_WRONLY: u64 = 1;
const O_CREAT: u64 = 0o100;
const O_EXCL: u64 = 0o200;
const O_TRUNC: u64 = 0o1000;
const O_APPEND: u64 = 0o2000;
const O_NONBLOCK: u64 = 0o4000;
const O_DIRECTORY: u64 = 0o200000;
const O_CLOEXEC: u64 = 0o2000000;

const AT_FDCWD: i64 = -100;
const AT_REMOVEDIR: u64 = 0x200;

// lseek whence
const SEEK_SET: i64 = 0;
const SEEK_CUR: i64 = 1;
const SEEK_END: i64 = 2;

// fcntl cmds
const F_DUPFD: u64 = 0;
const F_GETFD: u64 = 1;
const F_SETFD: u64 = 2;
const F_GETFL: u64 = 3;
const F_SETFL: u64 = 4;
const F_DUPFD_CLOEXEC: u64 = 1030;
const FD_CLOEXEC: u32 = 1;

// arch_prctl
const ARCH_SET_FS: u64 = 0x1002;
const ARCH_GET_FS: u64 = 0x1003;

// ioctl
const TCGETS: u64 = 0x5401;
const TCSETS: u64 = 0x5402;
const TCSETSW: u64 = 0x5403;
const TCSETSF: u64 = 0x5404;
const TIOCGPGRP: u64 = 0x540F;
const TIOCSPGRP: u64 = 0x5410;
const TIOCGWINSZ: u64 = 0x5413;
const TIOCSWINSZ: u64 = 0x5414;
const FIONREAD: u64 = 0x541B;
const TIOCGPTN: u64 = 0x80045430;
const TIOCSPTLCK: u64 = 0x40045431;

// poll events
const POLLIN: i16 = 0x0001;
const POLLOUT: i16 = 0x0004;
const POLLERR: i16 = 0x0008;
const POLLHUP: i16 = 0x0010;
const POLLNVAL: i16 = 0x0020;

// futex ops
const FUTEX_WAIT: u64 = 0;
const FUTEX_WAKE: u64 = 1;
const FUTEX_WAIT_BITSET: u64 = 9;
const FUTEX_WAKE_BITSET: u64 = 10;

// clone flags
const CLONE_VM: u64 = 0x0000_0100;
const CLONE_THREAD: u64 = 0x0001_0000;
const CLONE_SETTLS: u64 = 0x0008_0000;
const CLONE_PARENT_SETTID: u64 = 0x0010_0000;
const CLONE_CHILD_CLEARTID: u64 = 0x0020_0000;
const CLONE_CHILD_SETTID: u64 = 0x0100_0000;

#[repr(C)]
#[derive(Copy, Clone)]
struct IoVec {
    iov_base: u64,
    iov_len: u64,
}

#[repr(C)]
#[derive(Copy, Clone)]
struct PollFd {
    fd: i32,
    events: i16,
    revents: i16,
}

#[repr(C)]
#[derive(Copy, Clone)]
struct LinuxStat {
    st_dev: u64,
    st_ino: u64,
    st_nlink: u64,
    st_mode: u32,
    st_uid: u32,
    st_gid: u32,
    __pad0: u32,
    st_rdev: u64,
    st_size: i64,
    st_blksize: i64,
    st_blocks: i64,
    st_atime: i64,
    st_atime_nsec: i64,
    st_mtime: i64,
    st_mtime_nsec: i64,
    st_ctime: i64,
    st_ctime_nsec: i64,
    __unused: [i64; 3],
}

#[repr(C)]
#[derive(Copy, Clone)]
struct LinuxStatFs {
    f_type: i64,
    f_bsize: i64,
    f_blocks: u64,
    f_bfree: u64,
    f_bavail: u64,
    f_files: u64,
    f_ffree: u64,
    f_fsid: [i32; 2],
    f_namelen: i64,
    f_frsize: i64,
    f_flags: i64,
    f_spare: [i64; 4],
}

#[repr(C)]
#[derive(Copy, Clone)]
struct Timespec {
    tv_sec: i64,
    tv_nsec: i64,
}

#[repr(C)]
#[derive(Copy, Clone)]
struct Timeval {
    tv_sec: i64,
    tv_usec: i64,
}

#[repr(C)]
#[derive(Copy, Clone)]
struct WinSize {
    ws_row: u16,
    ws_col: u16,
    ws_xpixel: u16,
    ws_ypixel: u16,
}

#[repr(C)]
#[derive(Copy, Clone)]
struct SigAction {
    sa_handler: u64,
    sa_flags: u64,
    sa_restorer: u64,
    sa_mask: u64,
}

#[repr(C)]
#[derive(Copy, Clone)]
struct SysInfo {
    uptime: i64,
    loads: [u64; 3],
    totalram: u64,
    freeram: u64,
    sharedram: u64,
    bufferram: u64,
    totalswap: u64,
    freeswap: u64,
    procs: u16,
    pad: u16,
    totalhigh: u64,
    freehigh: u64,
    mem_unit: u32,
}

#[repr(C)]
#[derive(Copy, Clone)]
struct Tms {
    tms_utime: i64,
    tms_stime: i64,
    tms_cutime: i64,
    tms_cstime: i64,
}

#[derive(Copy, Clone, Eq, PartialEq)]
enum FdKind {
    Empty,
    Stdin,
    Stdout,
    Stderr,
    File,
    Dir,
    PipeRead,
    PipeWrite,
    EventFd,
    PtyMaster,
    PtySlave,
    DevNull,
    DevZero,
    DevUrandom,
}

#[derive(Copy, Clone)]
struct FdEntry {
    kind: FdKind,
    flags: u64,
    fd_flags: u32,
    offset: usize,
    aux_id: usize,
    path_len: usize,
    path: [u8; MAX_PATH],
}

impl FdEntry {
    const fn empty() -> Self {
        Self {
            kind: FdKind::Empty,
            flags: 0,
            fd_flags: 0,
            offset: 0,
            aux_id: 0,
            path_len: 0,
            path: [0; MAX_PATH],
        }
    }
}

#[derive(Copy, Clone)]
struct PipeChan {
    used: bool,
    readers: u16,
    writers: u16,
    head: usize,
    tail: usize,
    len: usize,
    buf: [u8; PIPE_BUF_SIZE],
}

impl PipeChan {
    const fn empty() -> Self {
        Self {
            used: false,
            readers: 0,
            writers: 0,
            head: 0,
            tail: 0,
            len: 0,
            buf: [0; PIPE_BUF_SIZE],
        }
    }
}

#[derive(Copy, Clone)]
struct PtyPair {
    used: bool,
    locked: bool,
    fg_pgid: i32,
    termios: [u8; 60],
    winsize: WinSize,
    m2s_head: usize,
    m2s_tail: usize,
    m2s_len: usize,
    m2s: [u8; PTY_BUF_SIZE],
    s2m_head: usize,
    s2m_tail: usize,
    s2m_len: usize,
    s2m: [u8; PTY_BUF_SIZE],
}

impl PtyPair {
    const fn empty() -> Self {
        Self {
            used: false,
            locked: true,
            fg_pgid: 1,
            termios: [0; 60],
            winsize: WinSize {
                ws_row: 36,
                ws_col: 120,
                ws_xpixel: 1200,
                ws_ypixel: 720,
            },
            m2s_head: 0,
            m2s_tail: 0,
            m2s_len: 0,
            m2s: [0; PTY_BUF_SIZE],
            s2m_head: 0,
            s2m_tail: 0,
            s2m_len: 0,
            s2m: [0; PTY_BUF_SIZE],
        }
    }

    fn init_defaults(&mut self) {
        self.used = true;
        self.locked = true;
        self.m2s_head = 0;
        self.m2s_tail = 0;
        self.m2s_len = 0;
        self.s2m_head = 0;
        self.s2m_tail = 0;
        self.s2m_len = 0;
        for b in self.termios.iter_mut() {
            *b = 0;
        }
        self.termios[0..4].copy_from_slice(&0x0500u32.to_le_bytes());
        self.termios[4..8].copy_from_slice(&0x0005u32.to_le_bytes());
        self.termios[12..16].copy_from_slice(&0x000Bu32.to_le_bytes());
    }

    fn is_canonical(&self) -> bool {
        let lflag = u32::from_le_bytes([
            self.termios[12],
            self.termios[13],
            self.termios[14],
            self.termios[15],
        ]);
        (lflag & 2) != 0
    }

    fn is_echo(&self) -> bool {
        let lflag = u32::from_le_bytes([
            self.termios[12],
            self.termios[13],
            self.termios[14],
            self.termios[15],
        ]);
        (lflag & 8) != 0
    }

    fn push_m2s(&mut self, b: u8) -> bool {
        if self.m2s_len >= PTY_BUF_SIZE {
            return false;
        }
        self.m2s[self.m2s_head] = b;
        self.m2s_head = (self.m2s_head + 1) % PTY_BUF_SIZE;
        self.m2s_len += 1;
        true
    }

    fn pop_m2s(&mut self) -> Option<u8> {
        if self.m2s_len == 0 {
            return None;
        }
        let b = self.m2s[self.m2s_tail];
        self.m2s_tail = (self.m2s_tail + 1) % PTY_BUF_SIZE;
        self.m2s_len -= 1;
        Some(b)
    }

    fn push_s2m(&mut self, b: u8) -> bool {
        if self.s2m_len >= PTY_BUF_SIZE {
            return false;
        }
        self.s2m[self.s2m_head] = b;
        self.s2m_head = (self.s2m_head + 1) % PTY_BUF_SIZE;
        self.s2m_len += 1;
        true
    }

    fn pop_s2m(&mut self) -> Option<u8> {
        if self.s2m_len == 0 {
            return None;
        }
        let b = self.s2m[self.s2m_tail];
        self.s2m_tail = (self.s2m_tail + 1) % PTY_BUF_SIZE;
        self.s2m_len -= 1;
        Some(b)
    }
}

#[derive(Copy, Clone)]
struct EventFdState {
    used: bool,
    refs: u16,
    counter: u64,
    semaphore: bool,
}

impl EventFdState {
    const fn empty() -> Self {
        Self { used: false, refs: 0, counter: 0, semaphore: false }
    }
}

#[derive(Copy, Clone)]
struct VmRegion {
    used: bool,
    start: u64,
    len: u64,
}

impl VmRegion {
    const fn empty() -> Self {
        Self { used: false, start: 0, len: 0 }
    }
}

#[derive(Copy, Clone)]
struct TaskPosix {
    inited: bool,
    tgid: usize,
    ppid: i32,
    pgid: i32,
    sid: i32,
    uid: u32,
    euid: u32,
    gid: u32,
    egid: u32,
    umask: u32,
    cwd_len: usize,
    cwd: [u8; MAX_PATH],
    brk_cur: u64,
    brk_min: u64,
    brk_max: u64,
    termios: [u8; 60],
    sig_mask: u64,
    sig_pending: u64,
    sig_actions: [SigAction; MAX_SIGNALS],
    tid_address: u64,
    rlimit_nofile: [u64; 2],
    rlimit_as: [u64; 2],
    vm_regions: [VmRegion; MAX_VM_REGIONS],
    fds: [FdEntry; MAX_FDS],
}

impl TaskPosix {
    const fn new() -> Self {
        Self {
            inited: false,
            tgid: 0,
            ppid: 0,
            pgid: 1,
            sid: 1,
            uid: 0,
            euid: 0,
            gid: 0,
            egid: 0,
            umask: 0o022,
            cwd_len: 1,
            cwd: {
                let mut b = [0u8; MAX_PATH];
                b[0] = b'/';
                b
            },
            brk_cur: 0,
            brk_min: 0,
            brk_max: 0,
            termios: [0; 60],
            sig_mask: 0,
            sig_pending: 0,
            sig_actions: [SigAction {
                sa_handler: 0,
                sa_flags: 0,
                sa_restorer: 0,
                sa_mask: 0,
            }; MAX_SIGNALS],
            tid_address: 0,
            rlimit_nofile: [MAX_FDS as u64, MAX_FDS as u64],
            rlimit_as: [2 * 1024 * 1024, 2 * 1024 * 1024],
            vm_regions: [VmRegion::empty(); MAX_VM_REGIONS],
            fds: [FdEntry::empty(); MAX_FDS],
        }
    }

    fn reset(&mut self, tid: usize) {
        self.inited = true;
        self.tgid = tid;
        self.ppid = 0;
        self.pgid = tid as i32;
        self.sid = tid as i32;
        self.uid = 0;
        self.euid = 0;
        self.gid = 0;
        self.egid = 0;
        self.umask = 0o022;
        self.cwd_len = 1;
        self.cwd[0] = b'/';
        self.cwd[1] = 0;
        self.brk_cur = 0;
        self.brk_min = 0;
        self.brk_max = 0;
        self.sig_mask = 0;
        self.sig_pending = 0;
        self.tid_address = 0;
        self.rlimit_nofile = [MAX_FDS as u64, MAX_FDS as u64];
        self.rlimit_as = [2 * 1024 * 1024, 2 * 1024 * 1024];
        for b in self.termios.iter_mut() {
            *b = 0;
        }
        self.termios[0..4].copy_from_slice(&0x0500u32.to_le_bytes());
        self.termios[4..8].copy_from_slice(&0x0005u32.to_le_bytes());
        self.termios[12..16].copy_from_slice(&0x000Bu32.to_le_bytes());
        for r in self.vm_regions.iter_mut() {
            *r = VmRegion::empty();
        }
        for fd in self.fds.iter_mut() {
            *fd = FdEntry::empty();
        }
        self.fds[0].kind = FdKind::Stdin;
        self.fds[1].kind = FdKind::Stdout;
        self.fds[2].kind = FdKind::Stderr;
    }

    fn is_canonical(&self) -> bool {
        let lflag = u32::from_le_bytes([
            self.termios[12],
            self.termios[13],
            self.termios[14],
            self.termios[15],
        ]);
        (lflag & 2) != 0
    }
}

#[derive(Copy, Clone)]
struct FutexWaiter {
    used: bool,
    uaddr: u64,
}

impl FutexWaiter {
    const fn empty() -> Self {
        Self { used: false, uaddr: 0 }
    }
}

struct PosixTable {
    tasks: [TaskPosix; MAX_TASKS],
    futex_waiters: [FutexWaiter; MAX_TASKS],
    poll_waiters: [bool; MAX_TASKS],
    pipes: [PipeChan; MAX_PIPES],
    eventfds: [EventFdState; MAX_EVENTFDS],
    ptys: [PtyPair; MAX_PTYS],
    io_buf: [u8; FILE_IO_BUF],
    dir_items: [Ext4DirItem; 64],
    rng_seed: u64,
}

static POSIX_LOCK: IrqSpinlock<PosixTable> = IrqSpinlock::new(PosixTable {
    tasks: [TaskPosix::new(); MAX_TASKS],
    futex_waiters: [FutexWaiter::empty(); MAX_TASKS],
    poll_waiters: [false; MAX_TASKS],
    pipes: [PipeChan::empty(); MAX_PIPES],
    eventfds: [EventFdState::empty(); MAX_EVENTFDS],
    ptys: [PtyPair::empty(); MAX_PTYS],
    io_buf: [0u8; FILE_IO_BUF],
    dir_items: [Ext4DirItem {
        name: [0; 256],
        file_type: 0,
    }; 64],
    rng_seed: 0x9E37_79B9_7F4A_7C15,
});

#[no_mangle]
pub extern "C" fn posix_cleanup_task(tid: i32) {
    if tid >= 0 && (tid as usize) < MAX_TASKS {
        let idx = tid as usize;
        let mut tbl = POSIX_LOCK.lock();
        tbl.futex_waiters[idx] = FutexWaiter::empty();
        tbl.poll_waiters[idx] = false;
        let t = tbl.tasks[idx];
        let is_leader = !t.inited || t.tgid == idx;
        if is_leader {
            for fd in 0..MAX_FDS {
                let ent = t.fds[fd];
                if ent.kind == FdKind::PipeRead && ent.aux_id < MAX_PIPES {
                    let p = &mut tbl.pipes[ent.aux_id];
                    if p.readers > 0 {
                        p.readers -= 1;
                    }
                    if p.readers == 0 && p.writers == 0 {
                        p.used = false;
                    }
                } else if ent.kind == FdKind::PipeWrite && ent.aux_id < MAX_PIPES {
                    let p = &mut tbl.pipes[ent.aux_id];
                    if p.writers > 0 {
                        p.writers -= 1;
                    }
                    if p.readers == 0 && p.writers == 0 {
                        p.used = false;
                    }
                }
            }
        }
        tbl.tasks[idx].inited = false;
    }
}

fn current_tid() -> usize {
    let tid = unsafe { sched_current_tid() };
    if tid >= 0 && (tid as usize) < MAX_TASKS {
        tid as usize
    } else {
        0
    }
}

fn current_tgid() -> usize {
    let tgid = unsafe { sched_current_tgid() };
    if tgid >= 0 && (tgid as usize) < MAX_TASKS {
        tgid as usize
    } else {
        current_tid()
    }
}

fn ensure_task_init(t: &mut TaskPosix, tid: usize) {
    if !t.inited {
        t.reset(tid);
    }
    if t.brk_max == 0 {
        let mut hstart = 0u64;
        let mut hend = 0u64;
        if unsafe { sched_current_heap_bounds(&mut hstart, &mut hend) } != 0 && hend > hstart {
            let span = hend - hstart;
            let brk_cap = (span / 4).min(4 * 1024 * 1024);
            t.brk_min = hstart;
            t.brk_max = hstart + brk_cap;
            t.brk_cur = hstart;
        } else {
            let mut base = 0u64;
            let mut size = 0u64;
            if unsafe { sched_current_user_bounds(&mut base, &mut size) } != 0 && size > 512 * 1024 {
                t.brk_min = base + size - 512 * 1024;
                t.brk_max = base + size - 64 * 1024;
                t.brk_cur = t.brk_min;
            }
        }
    }
}

fn wake_poll_waiters_locked(tbl: &mut PosixTable) {
    for tid in 0..MAX_TASKS {
        if tbl.poll_waiters[tid] {
            tbl.poll_waiters[tid] = false;
            let _ = unsafe { sched_wake_task(tid as i32) };
        }
    }
}

fn vm_overlaps(a_start: u64, a_len: u64, b_start: u64, b_len: u64) -> bool {
    let a_end = a_start.saturating_add(a_len);
    let b_end = b_start.saturating_add(b_len);
    a_start < b_end && b_start < a_end
}

fn vm_alloc_region(t: &mut TaskPosix, hint: u64, len: u64, fixed: bool) -> Result<u64, i64> {
    let mut hstart = 0u64;
    let mut hend = 0u64;
    if unsafe { sched_current_heap_bounds(&mut hstart, &mut hend) } == 0 || hend <= hstart {
        hstart = t.brk_min;
        hend = t.brk_max;
    }
    let floor = t.brk_max.max(hstart);
    if hend <= floor || len > (hend - floor) {
        return Err(-ENOMEM);
    }

    if fixed {
        if (hint & 4095) != 0 || hint < floor || hint.saturating_add(len) > hend {
            return Err(-EINVAL);
        }
        let end = hint + len;
        for i in 0..MAX_VM_REGIONS {
            if !t.vm_regions[i].used { continue; }
            let r = t.vm_regions[i];
            if !vm_overlaps(r.start, r.len, hint, len) { continue; }
            let r_end = r.start + r.len;
            if r.start >= hint && r_end <= end {
                t.vm_regions[i].used = false;
            } else if r.start < hint && r_end > end {
                t.vm_regions[i].len = hint - r.start;
                for j in 0..MAX_VM_REGIONS {
                    if !t.vm_regions[j].used {
                        t.vm_regions[j] = VmRegion { used: true, start: end, len: r_end - end };
                        break;
                    }
                }
            } else if r.start < hint {
                t.vm_regions[i].len = hint - r.start;
            } else {
                t.vm_regions[i].start = end;
                t.vm_regions[i].len = r_end - end;
            }
        }
        for i in 0..MAX_VM_REGIONS {
            if !t.vm_regions[i].used {
                t.vm_regions[i] = VmRegion { used: true, start: hint, len };
                unsafe { core::ptr::write_bytes(hint as *mut u8, 0, len as usize); }
                return Ok(hint);
            }
        }
        return Err(-ENOMEM);
    }

    let mut cand = floor;
    loop {
        if cand.saturating_add(len) > hend {
            return Err(-ENOMEM);
        }
        let mut conflict_end = 0u64;
        for i in 0..MAX_VM_REGIONS {
            if !t.vm_regions[i].used { continue; }
            let r = t.vm_regions[i];
            if vm_overlaps(cand, len, r.start, r.len) {
                let re = r.start + r.len;
                if re > conflict_end { conflict_end = re; }
            }
        }
        if conflict_end == 0 {
            for i in 0..MAX_VM_REGIONS {
                if !t.vm_regions[i].used {
                    t.vm_regions[i] = VmRegion { used: true, start: cand, len };
                    unsafe { core::ptr::write_bytes(cand as *mut u8, 0, len as usize); }
                    return Ok(cand);
                }
            }
            return Err(-ENOMEM);
        }
        cand = (conflict_end + 4095) & !4095;
    }
}

fn vm_free_region(t: &mut TaskPosix, addr: u64, len: u64) -> i64 {
    if (addr & 4095) != 0 || len == 0 {
        return -EINVAL;
    }
    let aligned_len = (len + 4095) & !4095;
    let end = addr.saturating_add(aligned_len);
    for i in 0..MAX_VM_REGIONS {
        if !t.vm_regions[i].used { continue; }
        let r = t.vm_regions[i];
        if !vm_overlaps(r.start, r.len, addr, aligned_len) { continue; }
        let r_end = r.start + r.len;
        if r.start >= addr && r_end <= end {
            t.vm_regions[i].used = false;
        } else if r.start < addr && r_end > end {
            t.vm_regions[i].len = addr - r.start;
            for j in 0..MAX_VM_REGIONS {
                if !t.vm_regions[j].used {
                    t.vm_regions[j] = VmRegion { used: true, start: end, len: r_end - end };
                    break;
                }
            }
        } else if r.start < addr {
            t.vm_regions[i].len = addr - r.start;
        } else {
            t.vm_regions[i].start = end;
            t.vm_regions[i].len = r_end - end;
        }
    }
    0
}

fn futex_wake_locked(tbl: &mut PosixTable, uaddr: u64, max_wake: usize) -> i64 {
    let mut woken = 0usize;
    for tid in 0..MAX_TASKS {
        if woken >= max_wake {
            break;
        }
        if tbl.futex_waiters[tid].used && tbl.futex_waiters[tid].uaddr == uaddr {
            tbl.futex_waiters[tid].used = false;
            if unsafe { sched_wake_task(tid as i32) } != 0 {
                woken += 1;
            }
        }
    }
    woken as i64
}

fn read_user<T: Copy>(uptr: u64) -> Option<T> {
    if uptr == 0 || unsafe { user_ptr_ok(uptr, size_of::<T>() as u64) } == 0 {
        return None;
    }
    Some(unsafe { core::ptr::read_unaligned(uptr as *const T) })
}

fn write_user<T: Copy>(uptr: u64, val: &T) -> bool {
    if uptr == 0 || unsafe { user_ptr_ok(uptr, size_of::<T>() as u64) } == 0 {
        return false;
    }
    unsafe { core::ptr::write_unaligned(uptr as *mut T, *val) };
    true
}

fn user_slice<'a>(uptr: u64, len: u64) -> Option<&'a [u8]> {
    if len == 0 {
        return Some(&[]);
    }
    if uptr == 0 || unsafe { user_ptr_ok(uptr, len) } == 0 {
        return None;
    }
    Some(unsafe { core::slice::from_raw_parts(uptr as *const u8, len as usize) })
}

fn user_slice_mut<'a>(uptr: u64, len: u64) -> Option<&'a mut [u8]> {
    if len == 0 {
        return Some(&mut []);
    }
    if uptr == 0 || unsafe { user_ptr_ok(uptr, len) } == 0 {
        return None;
    }
    Some(unsafe { core::slice::from_raw_parts_mut(uptr as *mut u8, len as usize) })
}

fn read_user_cstr<'a>(uptr: u64, dst: &'a mut [u8]) -> Option<&'a str> {
    if uptr == 0 || dst.is_empty() {
        return None;
    }
    let max = dst.len() - 1;
    let mut i = 0usize;
    while i < max {
        let addr = uptr.checked_add(i as u64)?;
        if unsafe { user_ptr_ok(addr, 1) } == 0 {
            return None;
        }
        let b = unsafe { *(addr as *const u8) };
        dst[i] = b;
        if b == 0 {
            return core::str::from_utf8(&dst[..i]).ok();
        }
        i += 1;
    }
    None
}

fn resolve_path_buf(cwd: &[u8], rel: &str, out: &mut [u8; MAX_PATH]) -> usize {
    let mut raw = [0u8; MAX_PATH * 2];
    let mut r = 0usize;
    let rb = rel.as_bytes();
    if rb.first() == Some(&b'/') {
        for &b in rb {
            if r < raw.len() {
                raw[r] = b;
                r += 1;
            }
        }
    } else {
        for &b in cwd {
            if b == 0 {
                break;
            }
            if r < raw.len() {
                raw[r] = b;
                r += 1;
            }
        }
        if r == 0 || raw[r - 1] != b'/' {
            if r < raw.len() {
                raw[r] = b'/';
                r += 1;
            }
        }
        for &b in rb {
            if r < raw.len() {
                raw[r] = b;
                r += 1;
            }
        }
    }

    let mut segs: [(usize, usize); 24] = [(0, 0); 24];
    let mut depth = 0usize;
    let mut i = 0usize;
    while i < r {
        while i < r && raw[i] == b'/' {
            i += 1;
        }
        if i >= r {
            break;
        }
        let start = i;
        while i < r && raw[i] != b'/' {
            i += 1;
        }
        let seg = &raw[start..i];
        if seg == b"." {
            continue;
        }
        if seg == b".." {
            if depth > 0 {
                depth -= 1;
            }
        } else if depth < segs.len() {
            segs[depth] = (start, i);
            depth += 1;
        }
    }

    if depth == 0 {
        out[0] = b'/';
        out[1] = 0;
        return 1;
    }
    let mut o = 0usize;
    for d in 0..depth {
        if o + 1 < MAX_PATH {
            out[o] = b'/';
            o += 1;
        }
        let (s, e) = segs[d];
        for k in s..e {
            if o + 1 < MAX_PATH {
                out[o] = raw[k];
                o += 1;
            }
        }
    }
    out[o] = 0;
    o
}

fn path_str(buf: &[u8; MAX_PATH], len: usize) -> &str {
    core::str::from_utf8(&buf[..len]).unwrap_or("/")
}

fn resolve_at(dirfd: i64, raw_path: &str, out: &mut [u8; MAX_PATH]) -> Result<usize, i64> {
    let tid = current_tid();
    let mut tbl = POSIX_LOCK.lock();
    ensure_task_init(&mut tbl.tasks[tid], tid);
    if raw_path.starts_with('/') || dirfd == AT_FDCWD {
        let cwd = tbl.tasks[tid].cwd;
        let clen = tbl.tasks[tid].cwd_len;
        Ok(resolve_path_buf(&cwd[..clen], raw_path, out))
    } else if dirfd >= 0 && (dirfd as usize) < MAX_FDS {
        let dfd = tbl.tasks[tid].fds[dirfd as usize];
        if dfd.kind != FdKind::Dir {
            return Err(-ENOTDIR);
        }
        Ok(resolve_path_buf(&dfd.path[..dfd.path_len], raw_path, out))
    } else {
        Err(-EBADF)
    }
}

fn fill_stat_for_path(path: &str, st: &mut LinuxStat) -> i64 {
    if path == "/dev/null" || path == "/dev/zero" || path == "/dev/urandom" || path == "/dev/ptmx" {
        *st = unsafe { core::mem::zeroed() };
        st.st_dev = 5;
        st.st_mode = 0o020666;
        st.st_nlink = 1;
        st.st_blksize = 4096;
        return 0;
    }
    let is_dir = ext4::ext4_is_dir(path);
    let ino_opt = ext4::ext4_find_inode_by_path(path);
    let Some(ino) = (if is_dir { ino_opt.or(Some(2)) } else { ino_opt }) else {
        return -ENOENT;
    };
    let size = if is_dir {
        4096i64
    } else {
        let mut tbl = POSIX_LOCK.lock();
        let n = ext4::ext4_read_file_to_buffer(path, &mut tbl.io_buf);
        if n < 0 { 0 } else { n as i64 }
    };

    *st = LinuxStat {
        st_dev: 1,
        st_ino: ino as u64,
        st_nlink: 1,
        st_mode: if is_dir { 0o040755 } else { 0o100644 },
        st_uid: 0,
        st_gid: 0,
        __pad0: 0,
        st_rdev: 0,
        st_size: size,
        st_blksize: 4096,
        st_blocks: (size + 511) / 512,
        st_atime: 0,
        st_atime_nsec: 0,
        st_mtime: 0,
        st_mtime_nsec: 0,
        st_ctime: 0,
        st_ctime_nsec: 0,
        __unused: [0; 3],
    };
    0
}

fn alloc_fd_in_task(t: &mut TaskPosix, min_fd: usize) -> Option<usize> {
    for fd in min_fd..MAX_FDS {
        if t.fds[fd].kind == FdKind::Empty {
            return Some(fd);
        }
    }
    None
}

fn close_fd_locked(tbl: &mut PosixTable, tid: usize, fd: usize) -> i64 {
    let ent = tbl.tasks[tid].fds[fd];
    if ent.kind == FdKind::Empty {
        return -EBADF;
    }
    if ent.kind == FdKind::PipeRead && ent.aux_id < MAX_PIPES {
        let p = &mut tbl.pipes[ent.aux_id];
        if p.readers > 0 {
            p.readers -= 1;
        }
        if p.readers == 0 && p.writers == 0 {
            p.used = false;
        }
    } else if ent.kind == FdKind::PipeWrite && ent.aux_id < MAX_PIPES {
        let p = &mut tbl.pipes[ent.aux_id];
        if p.writers > 0 {
            p.writers -= 1;
        }
        if p.readers == 0 && p.writers == 0 {
            p.used = false;
        }
        wake_poll_waiters_locked(tbl);
    } else if ent.kind == FdKind::EventFd && ent.aux_id < MAX_EVENTFDS {
        let e = &mut tbl.eventfds[ent.aux_id];
        if e.refs > 0 { e.refs -= 1; }
        if e.refs == 0 { e.used = false; }
    } else if ent.kind == FdKind::PtyMaster && ent.aux_id < MAX_PTYS {
        tbl.ptys[ent.aux_id].used = false;
    }
    tbl.tasks[tid].fds[fd] = FdEntry::empty();
    0
}

fn parse_pts_index(path: &str) -> Option<usize> {
    let rest = path.strip_prefix("/dev/pts/")?;
    if rest.is_empty() {
        return None;
    }
    let mut val = 0usize;
    for &b in rest.as_bytes() {
        if b < b'0' || b > b'9' {
            return None;
        }
        val = val * 10 + (b - b'0') as usize;
    }
    if val < MAX_PTYS { Some(val) } else { None }
}

fn sys_posix_open(dirfd: i64, pathname_ptr: u64, flags: u64) -> i64 {
    let mut pbuf = [0u8; MAX_PATH];
    let Some(raw_path) = read_user_cstr(pathname_ptr, &mut pbuf) else {
        return -EFAULT;
    };

    let mut resolved = [0u8; MAX_PATH];
    let rlen = match resolve_at(dirfd, raw_path, &mut resolved) {
        Ok(n) => n,
        Err(e) => return e,
    };

    let path = path_str(&resolved, rlen);
    let tid = current_tid();

    // Виртуальные устройства
    if path == "/dev/null" || path == "/dev/zero" || path == "/dev/urandom" {
        let mut tbl = POSIX_LOCK.lock();
        ensure_task_init(&mut tbl.tasks[tid], tid);
        let Some(fd) = alloc_fd_in_task(&mut tbl.tasks[tid], 3) else {
            return -EMFILE;
        };
        let kind = match path {
            "/dev/null" => FdKind::DevNull,
            "/dev/zero" => FdKind::DevZero,
            _ => FdKind::DevUrandom,
        };
        tbl.tasks[tid].fds[fd] = FdEntry {
            kind,
            flags,
            fd_flags: if (flags & O_CLOEXEC) != 0 { FD_CLOEXEC } else { 0 },
            offset: 0,
            aux_id: 0,
            path_len: rlen,
            path: resolved,
        };
        return fd as i64;
    }

    if path == "/dev/ptmx" {
        let mut tbl = POSIX_LOCK.lock();
        ensure_task_init(&mut tbl.tasks[tid], tid);
        let mut pty_idx = None;
        for i in 0..MAX_PTYS {
            if !tbl.ptys[i].used {
                tbl.ptys[i].init_defaults();
                pty_idx = Some(i);
                break;
            }
        }
        let Some(pid) = pty_idx else {
            return -EMFILE;
        };
        let Some(fd) = alloc_fd_in_task(&mut tbl.tasks[tid], 3) else {
            tbl.ptys[pid].used = false;
            return -EMFILE;
        };
        tbl.tasks[tid].fds[fd] = FdEntry {
            kind: FdKind::PtyMaster,
            flags,
            fd_flags: if (flags & O_CLOEXEC) != 0 { FD_CLOEXEC } else { 0 },
            offset: 0,
            aux_id: pid,
            path_len: rlen,
            path: resolved,
        };
        return fd as i64;
    }

    if let Some(pid) = parse_pts_index(path) {
        let mut tbl = POSIX_LOCK.lock();
        ensure_task_init(&mut tbl.tasks[tid], tid);
        if !tbl.ptys[pid].used || tbl.ptys[pid].locked {
            return -ENOENT;
        }
        let Some(fd) = alloc_fd_in_task(&mut tbl.tasks[tid], 3) else {
            return -EMFILE;
        };
        tbl.tasks[tid].fds[fd] = FdEntry {
            kind: FdKind::PtySlave,
            flags,
            fd_flags: if (flags & O_CLOEXEC) != 0 { FD_CLOEXEC } else { 0 },
            offset: 0,
            aux_id: pid,
            path_len: rlen,
            path: resolved,
        };
        return fd as i64;
    }

    let is_dir = ext4::ext4_is_dir(path);
    let exists = is_dir || ext4::ext4_find_inode_by_path(path).is_some();

    if (flags & O_DIRECTORY) != 0 && exists && !is_dir {
        return -ENOTDIR;
    }
    if is_dir && (flags & O_ACCMODE) != O_RDONLY {
        return -EISDIR;
    }
    if exists && (flags & (O_CREAT | O_EXCL)) == (O_CREAT | O_EXCL) {
        return -EEXIST;
    }
    if !exists {
        if (flags & O_CREAT) != 0 {
            let (dir, name) = ext4::ext4_split_path(path);
            let cr = ext4::ext4_create_file(dir, name, ext4::EXT4_MODE_FILE, &[]);
            if cr < 0 {
                return -EACCES;
            }
        } else {
            return -ENOENT;
        }
    } else if (flags & O_TRUNC) != 0 && !is_dir && (flags & O_ACCMODE) != O_RDONLY {
        let (dir, name) = ext4::ext4_split_path(path);
        let _ = ext4::ext4_create_file(dir, name, ext4::EXT4_MODE_FILE, &[]);
    }

    let mut tbl = POSIX_LOCK.lock();
    ensure_task_init(&mut tbl.tasks[tid], tid);

    let mut initial_off = 0usize;
    if !is_dir && (flags & O_APPEND) != 0 {
        let n = ext4::ext4_read_file_to_buffer(path, &mut tbl.io_buf);
        if n > 0 {
            initial_off = n as usize;
        }
    }

    let Some(fd) = alloc_fd_in_task(&mut tbl.tasks[tid], 3) else {
        return -EMFILE;
    };
    tbl.tasks[tid].fds[fd] = FdEntry {
        kind: if is_dir { FdKind::Dir } else { FdKind::File },
        flags,
        fd_flags: if (flags & O_CLOEXEC) != 0 { FD_CLOEXEC } else { 0 },
        offset: initial_off,
        aux_id: 0,
        path_len: rlen,
        path: resolved,
    };
    fd as i64
}

fn sys_posix_read_at(fd: i64, buf_ptr: u64, count: u64, explicit_off: Option<usize>) -> i64 {
    if count == 0 {
        return 0;
    }
    let Some(dst) = user_slice_mut(buf_ptr, count) else {
        return -EFAULT;
    };
    if fd < 0 || (fd as usize) >= MAX_FDS {
        return -EBADF;
    }

    let tid = current_tid();
    let (entry, canonical) = {
        let mut tbl = POSIX_LOCK.lock();
        ensure_task_init(&mut tbl.tasks[tid], tid);
        (tbl.tasks[tid].fds[fd as usize], tbl.tasks[tid].is_canonical())
    };

    match entry.kind {
        FdKind::Empty | FdKind::Stdout | FdKind::Stderr | FdKind::PipeWrite => -EBADF,
        FdKind::DevNull => 0,
        FdKind::DevZero => {
            for b in dst.iter_mut() {
                *b = 0;
            }
            dst.len() as i64
        }
        FdKind::DevUrandom => {
            let mut tbl = POSIX_LOCK.lock();
            let mut s = tbl.rng_seed ^ unsafe { sched_get_total_ticks() };
            for b in dst.iter_mut() {
                s ^= s << 13;
                s ^= s >> 7;
                s ^= s << 17;
                *b = (s & 0xFF) as u8;
            }
            tbl.rng_seed = s;
            dst.len() as i64
        }
        FdKind::Stdin => {
            let read_one = || -> u8 {
                if crate::syscall::tty_capture_active() {
                    loop {
                        if let Some(b) = crate::syscall::tty_in_read_byte() {
                            return b;
                        }
                        if !crate::syscall::tty_capture_active() {
                            return 0;
                        }
                        unsafe { sched_yield() };
                    }
                } else {
                    let ch = unsafe { kbd_wait_char() };
                    if ch <= 0 { 0 } else { ch as u8 }
                }
            };
            if !canonical {
                let b = read_one();
                if b == 0 {
                    return 0;
                }
                dst[0] = b;
                return 1;
            }
            let mut n = 0usize;
            while n < dst.len() {
                let b = read_one();
                if b == 0 {
                    break;
                }
                dst[n] = b;
                n += 1;
                if b == b'\n' || b == b'\r' {
                    dst[n - 1] = b'\n';
                    break;
                }
            }
            n as i64
        }
        FdKind::EventFd => {
            let eid = entry.aux_id;
            if eid >= MAX_EVENTFDS || dst.len() < 8 {
                return -EINVAL;
            }
            loop {
                {
                    let mut tbl = POSIX_LOCK.lock();
                    let e = &mut tbl.eventfds[eid];
                    if e.counter > 0 {
                        let val = if e.semaphore {
                            e.counter -= 1;
                            1u64
                        } else {
                            let v = e.counter;
                            e.counter = 0;
                            v
                        };
                        dst[..8].copy_from_slice(&val.to_le_bytes());
                        wake_poll_waiters_locked(&mut tbl);
                        return 8;
                    }
                    if (entry.flags & O_NONBLOCK) != 0 {
                        return -EAGAIN;
                    }
                    tbl.poll_waiters[tid] = true;
                    unsafe { sched_prepare_block_current() };
                }
                unsafe { sched_block_current() };
            }
        }
        FdKind::PipeRead => {
            let pid = entry.aux_id;
            if pid >= MAX_PIPES {
                return -EBADF;
            }
            loop {
                let mut tbl = POSIX_LOCK.lock();
                let p = &mut tbl.pipes[pid];
                if p.len > 0 {
                    let take = p.len.min(dst.len());
                    for i in 0..take {
                        dst[i] = p.buf[p.tail];
                        p.tail = (p.tail + 1) % PIPE_BUF_SIZE;
                    }
                    p.len -= take;
                    return take as i64;
                }
                if p.writers == 0 {
                    return 0;
                }
                if (entry.flags & O_NONBLOCK) != 0 {
                    return -EAGAIN;
                }
                drop(tbl);
                unsafe { sched_yield() };
            }
        }
        FdKind::PtyMaster => {
            let pid = entry.aux_id;
            if pid >= MAX_PTYS {
                return -EBADF;
            }
            loop {
                let mut tbl = POSIX_LOCK.lock();
                let p = &mut tbl.ptys[pid];
                if p.s2m_len > 0 {
                    let mut n = 0usize;
                    while n < dst.len() {
                        let Some(b) = p.pop_s2m() else { break };
                        dst[n] = b;
                        n += 1;
                    }
                    return n as i64;
                }
                if (entry.flags & O_NONBLOCK) != 0 {
                    return -EAGAIN;
                }
                drop(tbl);
                unsafe { sched_yield() };
            }
        }
        FdKind::PtySlave => {
            let pid = entry.aux_id;
            if pid >= MAX_PTYS {
                return -EBADF;
            }
            loop {
                let mut tbl = POSIX_LOCK.lock();
                let p = &mut tbl.ptys[pid];
                if p.m2s_len > 0 {
                    let canon = p.is_canonical();
                    let mut n = 0usize;
                    while n < dst.len() {
                        let Some(b) = p.pop_m2s() else { break };
                        dst[n] = b;
                        n += 1;
                        if !canon || b == b'\n' {
                            break;
                        }
                    }
                    return n as i64;
                }
                if (entry.flags & O_NONBLOCK) != 0 {
                    return -EAGAIN;
                }
                drop(tbl);
                unsafe { sched_yield() };
            }
        }
        FdKind::Dir => -EISDIR,
        FdKind::File => {
            let mut tbl = POSIX_LOCK.lock();
            let path = path_str(&entry.path, entry.path_len);
            let total = ext4::ext4_read_file_to_buffer(path, &mut tbl.io_buf);
            if total < 0 {
                return -ENOENT;
            }
            let total_u = total as usize;
            let off = explicit_off.unwrap_or(entry.offset);
            if off >= total_u {
                return 0;
            }
            let avail = total_u - off;
            let n = avail.min(dst.len());
            dst[..n].copy_from_slice(&tbl.io_buf[off..off + n]);
            if explicit_off.is_none() {
                tbl.tasks[tid].fds[fd as usize].offset += n;
            }
            n as i64
        }
    }
}

fn sys_posix_write_at(fd: i64, buf_ptr: u64, count: u64, explicit_off: Option<usize>) -> i64 {
    if count == 0 {
        return 0;
    }
    let Some(src) = user_slice(buf_ptr, count) else {
        return -EFAULT;
    };
    if fd < 0 || (fd as usize) >= MAX_FDS {
        return -EBADF;
    }

    let tid = current_tid();
    let entry = {
        let mut tbl = POSIX_LOCK.lock();
        ensure_task_init(&mut tbl.tasks[tid], tid);
        tbl.tasks[tid].fds[fd as usize]
    };

    match entry.kind {
        FdKind::Empty | FdKind::Stdin | FdKind::Dir | FdKind::PipeRead => -EBADF,
        FdKind::DevNull | FdKind::DevZero | FdKind::DevUrandom => src.len() as i64,
        FdKind::Stdout | FdKind::Stderr => sys_write(buf_ptr, count),
        FdKind::PipeWrite => {
            let pid = entry.aux_id;
            if pid >= MAX_PIPES {
                return -EBADF;
            }
            let mut written = 0usize;
            while written < src.len() {
                let mut tbl = POSIX_LOCK.lock();
                let p = &mut tbl.pipes[pid];
                if p.readers == 0 {
                    return if written > 0 { written as i64 } else { -EPIPE };
                }
                while written < src.len() && p.len < PIPE_BUF_SIZE {
                    p.buf[p.head] = src[written];
                    p.head = (p.head + 1) % PIPE_BUF_SIZE;
                    p.len += 1;
                    written += 1;
                }
                if written > 0 {
                    wake_poll_waiters_locked(&mut tbl);
                }
                if written == src.len() || (entry.flags & O_NONBLOCK) != 0 {
                    return if written > 0 { written as i64 } else { -EAGAIN };
                }
                drop(tbl);
                unsafe { sched_yield() };
            }
            written as i64
        }
        FdKind::EventFd => {
            let eid = entry.aux_id;
            if eid >= MAX_EVENTFDS || src.len() < 8 {
                return -EINVAL;
            }
            let val = u64::from_le_bytes([
                src[0], src[1], src[2], src[3], src[4], src[5], src[6], src[7],
            ]);
            if val == u64::MAX {
                return -EINVAL;
            }
            loop {
                {
                    let mut tbl = POSIX_LOCK.lock();
                    let e = &mut tbl.eventfds[eid];
                    if let Some(next) = e.counter.checked_add(val) {
                        if next < u64::MAX {
                            e.counter = next;
                            wake_poll_waiters_locked(&mut tbl);
                            return 8;
                        }
                    }
                    if (entry.flags & O_NONBLOCK) != 0 {
                        return -EAGAIN;
                    }
                    tbl.poll_waiters[tid] = true;
                    unsafe { sched_prepare_block_current() };
                }
                unsafe { sched_block_current() };
            }
        }
        FdKind::PtyMaster => {
            let pid = entry.aux_id;
            if pid >= MAX_PTYS {
                return -EBADF;
            }
            let mut tbl = POSIX_LOCK.lock();
            let p = &mut tbl.ptys[pid];
            let echo = p.is_echo();
            let mut n = 0usize;
            for &b in src {
                if !p.push_m2s(b) {
                    break;
                }
                if echo {
                    let _ = p.push_s2m(b);
                }
                n += 1;
            }
            n as i64
        }
        FdKind::PtySlave => {
            let pid = entry.aux_id;
            if pid >= MAX_PTYS {
                return -EBADF;
            }
            let mut tbl = POSIX_LOCK.lock();
            let p = &mut tbl.ptys[pid];
            let mut n = 0usize;
            for &b in src {
                if b == b'\n' {
                    let _ = p.push_s2m(b'\r');
                }
                if !p.push_s2m(b) {
                    break;
                }
                n += 1;
            }
            n as i64
        }
        FdKind::File => {
            if (entry.flags & O_ACCMODE) == O_RDONLY {
                return -EBADF;
            }
            let mut tbl = POSIX_LOCK.lock();
            let path = path_str(&entry.path, entry.path_len);
            let prev = ext4::ext4_read_file_to_buffer(path, &mut tbl.io_buf);
            let mut cur_len = if prev > 0 { prev as usize } else { 0 };
            let off = explicit_off.unwrap_or(entry.offset);
            if off.saturating_add(src.len()) > FILE_IO_BUF {
                return -EINVAL;
            }
            if off > cur_len {
                for i in cur_len..off {
                    tbl.io_buf[i] = 0;
                }
            }
            tbl.io_buf[off..off + src.len()].copy_from_slice(src);
            if off + src.len() > cur_len {
                cur_len = off + src.len();
            }
            let (dir, name) = ext4::ext4_split_path(path);
            let res = ext4::ext4_create_file(dir, name, ext4::EXT4_MODE_FILE, &tbl.io_buf[..cur_len]);
            if res < 0 {
                return -EACCES;
            }
            if explicit_off.is_none() {
                tbl.tasks[tid].fds[fd as usize].offset = off + src.len();
            }
            src.len() as i64
        }
    }
}

fn sys_posix_pipe(fds_ptr: u64, flags: u64) -> i64 {
    let tid = current_tid();
    let mut tbl = POSIX_LOCK.lock();
    ensure_task_init(&mut tbl.tasks[tid], tid);

    let mut pipe_idx = None;
    for i in 0..MAX_PIPES {
        if !tbl.pipes[i].used {
            tbl.pipes[i] = PipeChan::empty();
            tbl.pipes[i].used = true;
            tbl.pipes[i].readers = 1;
            tbl.pipes[i].writers = 1;
            pipe_idx = Some(i);
            break;
        }
    }
    let Some(pid) = pipe_idx else {
        return -EMFILE;
    };

    let Some(rfd) = alloc_fd_in_task(&mut tbl.tasks[tid], 3) else {
        tbl.pipes[pid].used = false;
        return -EMFILE;
    };
    let clo = if (flags & O_CLOEXEC) != 0 { FD_CLOEXEC } else { 0 };
    tbl.tasks[tid].fds[rfd] = FdEntry {
        kind: FdKind::PipeRead,
        flags,
        fd_flags: clo,
        offset: 0,
        aux_id: pid,
        path_len: 0,
        path: [0; MAX_PATH],
    };

    let Some(wfd) = alloc_fd_in_task(&mut tbl.tasks[tid], rfd + 1) else {
        tbl.tasks[tid].fds[rfd] = FdEntry::empty();
        tbl.pipes[pid].used = false;
        return -EMFILE;
    };
    tbl.tasks[tid].fds[wfd] = FdEntry {
        kind: FdKind::PipeWrite,
        flags,
        fd_flags: clo,
        offset: 0,
        aux_id: pid,
        path_len: 0,
        path: [0; MAX_PATH],
    };

    let pair = [rfd as i32, wfd as i32];
    if !write_user(fds_ptr, &pair) {
        let _ = close_fd_locked(&mut tbl, tid, rfd);
        let _ = close_fd_locked(&mut tbl, tid, wfd);
        return -EFAULT;
    }
    0
}

fn sys_posix_poll(fds_ptr: u64, nfds: u64, timeout_ms: i64) -> i64 {
    if nfds > 64 {
        return -EINVAL;
    }
    if nfds == 0 {
        if timeout_ms > 0 {
            let ticks_wait = (timeout_ms as u64 + 9) / 10;
            let start = unsafe { sched_get_total_ticks() };
            while unsafe { sched_get_total_ticks() }.saturating_sub(start) < ticks_wait {
                unsafe { sched_yield() };
            }
        }
        return 0;
    }
    let tid = current_tid();
    let start_ticks = unsafe { sched_get_total_ticks() };
    let wait_ticks = if timeout_ms < 0 {
        u64::MAX
    } else {
        (timeout_ms as u64 + 9) / 10
    };

    loop {
        let mut ready = 0i64;
        {
            let mut tbl = POSIX_LOCK.lock();
            ensure_task_init(&mut tbl.tasks[tid], tid);
            for i in 0..nfds {
                let p_addr = fds_ptr + i * size_of::<PollFd>() as u64;
                let Some(mut pfd) = read_user::<PollFd>(p_addr) else {
                    return -EFAULT;
                };
                pfd.revents = 0;
                if pfd.fd < 0 {
                    let _ = write_user(p_addr, &pfd);
                    continue;
                }
                if (pfd.fd as usize) >= MAX_FDS {
                    pfd.revents = POLLNVAL;
                    ready += 1;
                    let _ = write_user(p_addr, &pfd);
                    continue;
                }
                let ent = tbl.tasks[tid].fds[pfd.fd as usize];
                match ent.kind {
                    FdKind::Empty => pfd.revents = POLLNVAL,
                    FdKind::Stdout | FdKind::Stderr | FdKind::DevNull | FdKind::DevZero | FdKind::DevUrandom | FdKind::File => {
                        pfd.revents = pfd.events & (POLLIN | POLLOUT);
                    }
                    FdKind::Stdin => {
                        if crate::syscall::tty_capture_active() {
                            pfd.revents = pfd.events & POLLIN;
                        }
                    }
                    FdKind::PipeRead => {
                        let p = &tbl.pipes[ent.aux_id];
                        if p.len > 0 {
                            pfd.revents |= pfd.events & POLLIN;
                        }
                        if p.writers == 0 {
                            pfd.revents |= POLLHUP;
                        }
                    }
                    FdKind::EventFd => {
                        let e = &tbl.eventfds[ent.aux_id];
                        if e.counter > 0 {
                            pfd.revents |= pfd.events & POLLIN;
                        }
                        if e.counter < u64::MAX - 1 {
                            pfd.revents |= pfd.events & POLLOUT;
                        }
                    }
                    FdKind::PipeWrite => {
                        let p = &tbl.pipes[ent.aux_id];
                        if p.readers == 0 {
                            pfd.revents |= POLLERR;
                        } else if p.len < PIPE_BUF_SIZE {
                            pfd.revents |= pfd.events & POLLOUT;
                        }
                    }
                    FdKind::PtyMaster => {
                        let p = &tbl.ptys[ent.aux_id];
                        if p.s2m_len > 0 {
                            pfd.revents |= pfd.events & POLLIN;
                        }
                        if p.m2s_len < PTY_BUF_SIZE {
                            pfd.revents |= pfd.events & POLLOUT;
                        }
                    }
                    FdKind::PtySlave => {
                        let p = &tbl.ptys[ent.aux_id];
                        if p.m2s_len > 0 {
                            pfd.revents |= pfd.events & POLLIN;
                        }
                        if p.s2m_len < PTY_BUF_SIZE {
                            pfd.revents |= pfd.events & POLLOUT;
                        }
                    }
                    FdKind::Dir => {
                        pfd.revents = pfd.events & POLLIN;
                    }
                }
                if pfd.revents != 0 {
                    ready += 1;
                }
                if !write_user(p_addr, &pfd) {
                    return -EFAULT;
                }
            }
        }
        if ready > 0 || timeout_ms == 0 {
            let mut tbl = POSIX_LOCK.lock();
            tbl.poll_waiters[tid] = false;
            return ready;
        }
        let now = unsafe { sched_get_total_ticks() };
        if timeout_ms >= 0 && now.saturating_sub(start_ticks) >= wait_ticks {
            let mut tbl = POSIX_LOCK.lock();
            tbl.poll_waiters[tid] = false;
            return 0;
        }
        {
            let mut tbl = POSIX_LOCK.lock();
            tbl.poll_waiters[tid] = true;
            unsafe { sched_prepare_block_current() };
        }
        if timeout_ms < 0 {
            unsafe { sched_block_current() };
        } else {
            unsafe { sched_block_current_until(start_ticks + wait_ticks) };
        }
    }
}

fn sys_posix_rename(old_dirfd: i64, old_ptr: u64, new_dirfd: i64, new_ptr: u64) -> i64 {
    let mut obuf = [0u8; MAX_PATH];
    let mut nbuf = [0u8; MAX_PATH];
    let Some(old_raw) = read_user_cstr(old_ptr, &mut obuf) else {
        return -EFAULT;
    };
    let Some(new_raw) = read_user_cstr(new_ptr, &mut nbuf) else {
        return -EFAULT;
    };
    let mut old_res = [0u8; MAX_PATH];
    let mut new_res = [0u8; MAX_PATH];
    let olen = match resolve_at(old_dirfd, old_raw, &mut old_res) {
        Ok(n) => n,
        Err(e) => return e,
    };
    let nlen = match resolve_at(new_dirfd, new_raw, &mut new_res) {
        Ok(n) => n,
        Err(e) => return e,
    };
    let old_path = path_str(&old_res, olen);
    let new_path = path_str(&new_res, nlen);
    if old_path == new_path {
        return 0;
    }
    if ext4::ext4_is_dir(old_path) {
        return -EISDIR;
    }
    let mut tbl = POSIX_LOCK.lock();
    let n = ext4::ext4_read_file_to_buffer(old_path, &mut tbl.io_buf);
    if n < 0 {
        return -ENOENT;
    }
    let (dir, name) = ext4::ext4_split_path(new_path);
    if ext4::ext4_create_file(dir, name, ext4::EXT4_MODE_FILE, &tbl.io_buf[..n as usize]) < 0 {
        return -EIO;
    }
    let _ = ext4::ext4_remove(old_path);
    0
}

fn sys_posix_dup_common(oldfd: i64, min_fd: usize, cloexec: bool) -> i64 {
    if oldfd < 0 || (oldfd as usize) >= MAX_FDS {
        return -EBADF;
    }
    let tid = current_tid();
    let mut tbl = POSIX_LOCK.lock();
    ensure_task_init(&mut tbl.tasks[tid], tid);
    let mut ent = tbl.tasks[tid].fds[oldfd as usize];
    if ent.kind == FdKind::Empty {
        return -EBADF;
    }
    if ent.kind == FdKind::PipeRead && ent.aux_id < MAX_PIPES {
        tbl.pipes[ent.aux_id].readers += 1;
    } else if ent.kind == FdKind::PipeWrite && ent.aux_id < MAX_PIPES {
        tbl.pipes[ent.aux_id].writers += 1;
    } else if ent.kind == FdKind::EventFd && ent.aux_id < MAX_EVENTFDS {
        tbl.eventfds[ent.aux_id].refs += 1;
    }
    ent.fd_flags = if cloexec { FD_CLOEXEC } else { 0 };
    let Some(nfd) = alloc_fd_in_task(&mut tbl.tasks[tid], min_fd) else {
        return -EMFILE;
    };
    tbl.tasks[tid].fds[nfd] = ent;
    nfd as i64
}

fn dbg_putc(b: u8) {
    unsafe {
        core::arch::asm!("out dx, al", in("dx") 0x3F8u16, in("al") b, options(nomem, nostack));
    }
}
fn dbg_str(s: &str) {
    for &b in s.as_bytes() {
        dbg_putc(b);
    }
}
fn dbg_hex(v: u64) {
    const H: &[u8; 16] = b"0123456789ABCDEF";
    dbg_str("0x");
    let mut started = false;
    let mut sh = 60i32;
    while sh >= 0 {
        let d = ((v >> sh) & 0xF) as usize;
        if d != 0 || started || sh == 0 {
            started = true;
            dbg_putc(H[d]);
        }
        sh -= 4;
    }
}

fn sys_posix_eventfd(initval: u64, flags: u64) -> i64 {
    let tid = current_tid();
    let mut tbl = POSIX_LOCK.lock();
    ensure_task_init(&mut tbl.tasks[tid], tid);

    let mut efd_idx = None;
    for i in 0..MAX_EVENTFDS {
        if !tbl.eventfds[i].used {
            tbl.eventfds[i] = EventFdState {
                used: true,
                refs: 1,
                counter: initval,
                semaphore: (flags & EFD_SEMAPHORE) != 0,
            };
            efd_idx = Some(i);
            break;
        }
    }
    let Some(eid) = efd_idx else {
        return -EMFILE;
    };
    let Some(fd) = alloc_fd_in_task(&mut tbl.tasks[tid], 3) else {
        tbl.eventfds[eid] = EventFdState::empty();
        return -EMFILE;
    };
    tbl.tasks[tid].fds[fd] = FdEntry {
        kind: FdKind::EventFd,
        flags: if (flags & O_NONBLOCK) != 0 { O_NONBLOCK } else { 0 },
        fd_flags: if (flags & O_CLOEXEC) != 0 { FD_CLOEXEC } else { 0 },
        offset: 0,
        aux_id: eid,
        path_len: 0,
        path: [0; MAX_PATH],
    };
    fd as i64
}

fn sys_posix_readlink(dirfd: i64, path_ptr: u64, buf_ptr: u64, bufsiz: u64) -> i64 {
    let mut pbuf = [0u8; MAX_PATH];
    let Some(raw) = read_user_cstr(path_ptr, &mut pbuf) else {
        return -EFAULT;
    };
    let mut resolved = [0u8; MAX_PATH];
    let rlen = match resolve_at(dirfd, raw, &mut resolved) {
        Ok(n) => n,
        Err(e) => return e,
    };
    let path = path_str(&resolved, rlen);
    if path == "/proc/self/exe" {
        let mut exe = [0u8; MAX_PATH];
        let elen = unsafe { sched_current_exe_path(exe.as_mut_ptr(), MAX_PATH as i32) };
        if elen <= 0 {
            return -ENOENT;
        }
        let copy_len = (elen as usize).min(bufsiz as usize);
        let Some(dst) = user_slice_mut(buf_ptr, copy_len as u64) else {
            return -EFAULT;
        };
        dst.copy_from_slice(&exe[..copy_len]);
        return copy_len as i64;
    }
    -EINVAL
}

#[no_mangle]
pub extern "C" fn posix_syscall_dispatch(
    num: u64,
    a1: u64,
    a2: u64,
    a3: u64,
    a4: u64,
    a5: u64,
    a6: u64,
) -> i64 {
    let _ = (a5, a6);
    match num {
        0 => sys_posix_read_at(a1 as i64, a2, a3, None),                               // read
        1 => sys_posix_write_at(a1 as i64, a2, a3, None),                              // write
        2 => sys_posix_open(AT_FDCWD, a1, a2),                                         // open
        3 => {                                                                         // close
            let fd = a1 as i64;
            if fd < 0 || (fd as usize) >= MAX_FDS {
                return -EBADF;
            }
            let tid = current_tid();
            let mut tbl = POSIX_LOCK.lock();
            ensure_task_init(&mut tbl.tasks[tid], tid);
            close_fd_locked(&mut tbl, tid, fd as usize)
        }
        4 | 6 => {                                                                     // stat, lstat
            let mut pbuf = [0u8; MAX_PATH];
            let Some(raw) = read_user_cstr(a1, &mut pbuf) else { return -EFAULT; };
            let mut resolved = [0u8; MAX_PATH];
            let rlen = match resolve_at(AT_FDCWD, raw, &mut resolved) {
                Ok(n) => n,
                Err(e) => return e,
            };
            let mut st = unsafe { core::mem::zeroed::<LinuxStat>() };
            let r = fill_stat_for_path(path_str(&resolved, rlen), &mut st);
            if r < 0 { return r; }
            if !write_user(a2, &st) { -EFAULT } else { 0 }
        }
        5 => {                                                                         // fstat
            let fd = a1 as i64;
            if fd < 0 || (fd as usize) >= MAX_FDS { return -EBADF; }
            let tid = current_tid();
            let ent = {
                let mut tbl = POSIX_LOCK.lock();
                ensure_task_init(&mut tbl.tasks[tid], tid);
                tbl.tasks[tid].fds[fd as usize]
            };
            let mut st = unsafe { core::mem::zeroed::<LinuxStat>() };
            match ent.kind {
                FdKind::Empty => return -EBADF,
                FdKind::Stdin | FdKind::Stdout | FdKind::Stderr | FdKind::PtyMaster | FdKind::PtySlave
                | FdKind::DevNull | FdKind::DevZero | FdKind::DevUrandom => {
                    st.st_mode = 0o020666;
                    st.st_blksize = 4096;
                }
                FdKind::PipeRead | FdKind::PipeWrite | FdKind::EventFd => {
                    st.st_mode = 0o010600;
                    st.st_blksize = 4096;
                }
                FdKind::File | FdKind::Dir => {
                    let r = fill_stat_for_path(path_str(&ent.path, ent.path_len), &mut st);
                    if r < 0 { return r; }
                }
            }
            if !write_user(a2, &st) { -EFAULT } else { 0 }
        }
        7 => sys_posix_poll(a1, a2, a3 as i64),                                        // poll
        8 => {                                                                         // lseek
            let fd = a1 as i64;
            let off = a2 as i64;
            let whence = a3 as i64;
            if fd < 0 || (fd as usize) >= MAX_FDS { return -EBADF; }
            let tid = current_tid();
            let mut tbl = POSIX_LOCK.lock();
            ensure_task_init(&mut tbl.tasks[tid], tid);
            let ent = tbl.tasks[tid].fds[fd as usize];
            if ent.kind != FdKind::File { return -EBADF; }
            let size = {
                let path = path_str(&ent.path, ent.path_len);
                let n = ext4::ext4_read_file_to_buffer(path, &mut tbl.io_buf);
                if n < 0 { 0i64 } else { n as i64 }
            };
            let new_off = match whence {
                SEEK_SET => off,
                SEEK_CUR => (ent.offset as i64).saturating_add(off),
                SEEK_END => size.saturating_add(off),
                _ => return -EINVAL,
            };
            if new_off < 0 { return -EINVAL; }
            tbl.tasks[tid].fds[fd as usize].offset = new_off as usize;
            new_off
        }
        9 => {                                                                         // mmap
            let len = (a2 + 4095) & !4095;
            if len == 0 { return -EINVAL; }
            let fixed = (a4 & MAP_FIXED) != 0;
            let anon = (a4 & MAP_ANONYMOUS) != 0;
            let fd = a5 as i32 as i64;
            let file_off = a6 as usize;
            let leader = current_tgid();
            let mut tbl = POSIX_LOCK.lock();
            ensure_task_init(&mut tbl.tasks[leader], leader);
            let addr = match vm_alloc_region(&mut tbl.tasks[leader], a1, len, fixed) {
                Ok(a) => a,
                Err(e) => return e,
            };
            if !anon && fd >= 0 && (fd as usize) < MAX_FDS {
                let ent = tbl.tasks[leader].fds[fd as usize];
                if ent.kind == FdKind::File {
                    let path = path_str(&ent.path, ent.path_len);
                    let total = ext4::ext4_read_file_to_buffer(path, &mut tbl.io_buf);
                    if total > 0 && file_off < (total as usize) {
                        let avail = (total as usize) - file_off;
                        let copy_n = avail.min(a2 as usize).min(len as usize);
                        unsafe {
                            let dst = core::slice::from_raw_parts_mut(addr as *mut u8, copy_n);
                            dst.copy_from_slice(&tbl.io_buf[file_off..file_off + copy_n]);
                        }
                    }
                }
            }
            addr as i64
        }
        11 => {                                                                        // munmap
            let leader = current_tgid();
            let mut tbl = POSIX_LOCK.lock();
            ensure_task_init(&mut tbl.tasks[leader], leader);
            vm_free_region(&mut tbl.tasks[leader], a1, a2)
        }
        10 | 26 | 27 | 28 => 0,                                                        // mprotect, msync, mincore, madvise
        12 => {                                                                        // brk
            let tid = current_tid();
            let mut tbl = POSIX_LOCK.lock();
            ensure_task_init(&mut tbl.tasks[tid], tid);
            let t = &mut tbl.tasks[tid];
            if a1 >= t.brk_min && a1 <= t.brk_max {
                if a1 > t.brk_cur {
                    unsafe { core::ptr::write_bytes(t.brk_cur as *mut u8, 0, (a1 - t.brk_cur) as usize); }
                }
                t.brk_cur = a1;
            }
            t.brk_cur as i64
        }
        13 => {                                                                        // rt_sigaction
            let sig = a1 as usize;
            if sig == 0 || sig >= MAX_SIGNALS || sig == 9 || sig == 19 { return -EINVAL; }
            let tid = current_tid();
            let mut tbl = POSIX_LOCK.lock();
            ensure_task_init(&mut tbl.tasks[tid], tid);
            if a3 != 0 && !write_user(a3, &tbl.tasks[tid].sig_actions[sig]) { return -EFAULT; }
            if a2 != 0 {
                let Some(act) = read_user::<SigAction>(a2) else { return -EFAULT; };
                tbl.tasks[tid].sig_actions[sig] = act;
            }
            0
        }
        14 => {                                                                        // rt_sigprocmask
            let tid = current_tid();
            let mut tbl = POSIX_LOCK.lock();
            ensure_task_init(&mut tbl.tasks[tid], tid);
            if a3 != 0 && !write_user(a3, &tbl.tasks[tid].sig_mask) { return -EFAULT; }
            if a2 != 0 {
                let Some(set) = read_user::<u64>(a2) else { return -EFAULT; };
                match a1 {
                    0 => tbl.tasks[tid].sig_mask |= set,
                    1 => tbl.tasks[tid].sig_mask &= !set,
                    2 => tbl.tasks[tid].sig_mask = set,
                    _ => return -EINVAL,
                }
            }
            0
        }
        15 => 0,                                                                       // rt_sigreturn
        16 => {                                                                        // ioctl
            let fd = a1 as i64;
            if fd < 0 || (fd as usize) >= MAX_FDS { return -EBADF; }
            let tid = current_tid();
            let ent = {
                let mut tbl = POSIX_LOCK.lock();
                ensure_task_init(&mut tbl.tasks[tid], tid);
                tbl.tasks[tid].fds[fd as usize]
            };
            match ent.kind {
                FdKind::PtyMaster | FdKind::PtySlave => {
                    let pid = ent.aux_id;
                    let mut tbl = POSIX_LOCK.lock();
                    let p = &mut tbl.ptys[pid];
                    match a2 {
                        TIOCGPTN => {
                            let idx = pid as u32;
                            if write_user(a3, &idx) { 0 } else { -EFAULT }
                        }
                        TIOCSPTLCK => {
                            let Some(v) = read_user::<i32>(a3) else { return -EFAULT; };
                            p.locked = v != 0;
                            0
                        }
                        TCGETS => {
                            let td = p.termios;
                            let Some(dst) = user_slice_mut(a3, 36) else { return -EFAULT; };
                            dst.copy_from_slice(&td[..36]);
                            0
                        }
                        TCSETS | TCSETSW | TCSETSF => {
                            let Some(src) = user_slice(a3, 36) else { return -EFAULT; };
                            p.termios[..36].copy_from_slice(src);
                            0
                        }
                        TIOCGWINSZ => {
                            let ws = p.winsize;
                            if write_user(a3, &ws) { 0 } else { -EFAULT }
                        }
                        TIOCSWINSZ => {
                            let Some(ws) = read_user::<WinSize>(a3) else { return -EFAULT; };
                            p.winsize = ws;
                            0
                        }
                        TIOCGPGRP => if write_user(a3, &p.fg_pgid) { 0 } else { -EFAULT },
                        TIOCSPGRP => {
                            let Some(pg) = read_user::<i32>(a3) else { return -EFAULT; };
                            p.fg_pgid = pg;
                            0
                        }
                        FIONREAD => {
                            let av = if ent.kind == FdKind::PtyMaster { p.s2m_len } else { p.m2s_len } as i32;
                            if write_user(a3, &av) { 0 } else { -EFAULT }
                        }
                        _ => -ENOTTY,
                    }
                }
                FdKind::Stdin | FdKind::Stdout | FdKind::Stderr => match a2 {
                    TCGETS => {
                        let tdata = {
                            let tbl = POSIX_LOCK.lock();
                            tbl.tasks[tid].termios
                        };
                        let Some(dst) = user_slice_mut(a3, 36) else { return -EFAULT; };
                        dst.copy_from_slice(&tdata[..36]);
                        0
                    }
                    TCSETS | TCSETSW | TCSETSF => {
                        let Some(src) = user_slice(a3, 36) else { return -EFAULT; };
                        let mut tbl = POSIX_LOCK.lock();
                        tbl.tasks[tid].termios[..36].copy_from_slice(src);
                        0
                    }
                    TIOCGWINSZ => {
                        let ws = if crate::syscall::tty_capture_active() {
                            WinSize { ws_row: 36, ws_col: 120, ws_xpixel: 1200, ws_ypixel: 720 }
                        } else {
                            WinSize { ws_row: 50, ws_col: 160, ws_xpixel: 1920, ws_ypixel: 1080 }
                        };
                        if write_user(a3, &ws) { 0 } else { -EFAULT }
                    }
                    TIOCGPGRP => {
                        let pg = POSIX_LOCK.lock().tasks[tid].pgid;
                        if write_user(a3, &pg) { 0 } else { -EFAULT }
                    }
                    TIOCSPGRP => 0,
                    _ => -ENOTTY,
                },
                _ => -ENOTTY,
            }
        }
        17 => sys_posix_read_at(a1 as i64, a2, a3, Some(a4 as usize)),                  // pread64
        18 => sys_posix_write_at(a1 as i64, a2, a3, Some(a4 as usize)),                 // pwrite64
        19 => {                                                                        // readv
            let mut total = 0i64;
            for i in 0..a3 {
                let Some(iov) = read_user::<IoVec>(a2 + i * size_of::<IoVec>() as u64) else { return -EFAULT; };
                if iov.iov_len == 0 { continue; }
                let r = sys_posix_read_at(a1 as i64, iov.iov_base, iov.iov_len, None);
                if r < 0 { return if total > 0 { total } else { r }; }
                total += r;
                if (r as u64) < iov.iov_len { break; }
            }
            total
        }
        20 => {                                                                        // writev
            let mut total = 0i64;
            for i in 0..a3 {
                let Some(iov) = read_user::<IoVec>(a2 + i * size_of::<IoVec>() as u64) else { return -EFAULT; };
                if iov.iov_len == 0 { continue; }
                let w = sys_posix_write_at(a1 as i64, iov.iov_base, iov.iov_len, None);
                if w < 0 { return if total > 0 { total } else { w }; }
                total += w;
            }
            total
        }
        21 => {                                                                        // access
            let mut pbuf = [0u8; MAX_PATH];
            let Some(raw) = read_user_cstr(a1, &mut pbuf) else { return -EFAULT; };
            let mut resolved = [0u8; MAX_PATH];
            let rlen = match resolve_at(AT_FDCWD, raw, &mut resolved) {
                Ok(n) => n,
                Err(e) => return e,
            };
            let path = path_str(&resolved, rlen);
            if ext4::ext4_is_dir(path) || ext4::ext4_find_inode_by_path(path).is_some() { 0 } else { -ENOENT }
        }
        22 => sys_posix_pipe(a1, 0),                                                   // pipe
        23 => {                                                                        // select (базовая поддержка)
            let nfds = a1 as usize;
            if nfds > MAX_FDS { return -EINVAL; }
            let mut ready = 0i64;
            let mut rmask = if a2 != 0 { read_user::<u64>(a2).unwrap_or(0) } else { 0 };
            let mut wmask = if a3 != 0 { read_user::<u64>(a3).unwrap_or(0) } else { 0 };
            let mut out_r = 0u64;
            let mut out_w = 0u64;
            let tid = current_tid();
            let mut tbl = POSIX_LOCK.lock();
            ensure_task_init(&mut tbl.tasks[tid], tid);
            for fd in 0..nfds {
                let bit = 1u64 << fd;
                let ent = tbl.tasks[tid].fds[fd];
                if (rmask & bit) != 0 {
                    let ok = match ent.kind {
                        FdKind::File | FdKind::DevZero | FdKind::DevUrandom => true,
                        FdKind::PipeRead => tbl.pipes[ent.aux_id].len > 0 || tbl.pipes[ent.aux_id].writers == 0,
                        FdKind::PtyMaster => tbl.ptys[ent.aux_id].s2m_len > 0,
                        FdKind::PtySlave => tbl.ptys[ent.aux_id].m2s_len > 0,
                        _ => false,
                    };
                    if ok { out_r |= bit; ready += 1; }
                }
                if (wmask & bit) != 0 && ent.kind != FdKind::Empty {
                    out_w |= bit;
                    ready += 1;
                }
            }
            let _ = (&mut rmask, &mut wmask);
            if a2 != 0 { let _ = write_user(a2, &out_r); }
            if a3 != 0 { let _ = write_user(a3, &out_w); }
            ready
        }
        24 => { unsafe { sched_yield() }; 0 }                                          // sched_yield
        25 => -ENOMEM,                                                                 // mremap
        32 => sys_posix_dup_common(a1 as i64, 0, false),                               // dup
        33 => {                                                                        // dup2
            let oldfd = a1 as i64;
            let newfd = a2 as i64;
            if oldfd < 0 || newfd < 0 || (oldfd as usize) >= MAX_FDS || (newfd as usize) >= MAX_FDS {
                return -EBADF;
            }
            if oldfd == newfd { return newfd; }
            let tid = current_tid();
            let mut tbl = POSIX_LOCK.lock();
            ensure_task_init(&mut tbl.tasks[tid], tid);
            let mut ent = tbl.tasks[tid].fds[oldfd as usize];
            if ent.kind == FdKind::Empty { return -EBADF; }
            let _ = close_fd_locked(&mut tbl, tid, newfd as usize);
            if ent.kind == FdKind::PipeRead && ent.aux_id < MAX_PIPES {
                tbl.pipes[ent.aux_id].readers += 1;
            } else if ent.kind == FdKind::PipeWrite && ent.aux_id < MAX_PIPES {
                tbl.pipes[ent.aux_id].writers += 1;
            } else if ent.kind == FdKind::EventFd && ent.aux_id < MAX_EVENTFDS {
                tbl.eventfds[ent.aux_id].refs += 1;
            }
            ent.fd_flags = 0;
            tbl.tasks[tid].fds[newfd as usize] = ent;
            newfd
        }
        34 => { unsafe { sched_yield() }; -EINTR }                                     // pause
        35 => {                                                                        // nanosleep
            let Some(ts) = read_user::<Timespec>(a1) else { return -EFAULT; };
            let ms = (ts.tv_sec.max(0) as u64) * 1000 + (ts.tv_nsec.max(0) as u64) / 1_000_000;
            let ticks_wait = (ms + 9) / 10;
            let start = unsafe { sched_get_total_ticks() };
            while unsafe { sched_get_total_ticks() }.saturating_sub(start) < ticks_wait {
                unsafe { sched_yield() };
            }
            0
        }
        36 | 38 => 0,                                                                  // getitimer, setitimer
        39 => current_tgid() as i64,                                                   // getpid
        186 => current_tid() as i64,                                                   // gettid
        53 => {                                                                        // socketpair
            if a1 == 1 { sys_posix_pipe(a4, 0) } else { -ENOSYS }
        }
        56 => {                                                                        // clone
            if (a1 & CLONE_VM) == 0 || (a1 & CLONE_THREAD) == 0 {
                return -ENOSYS;
            }
            let ptid = current_tid();
            let ptgid = current_tgid();
            let has_tls = if (a1 & CLONE_SETTLS) != 0 { 1 } else { 0 };
            let child_tid = unsafe { sched_clone_user_thread(a2, a5, has_tls) };
            if child_tid < 0 || (child_tid as usize) >= MAX_TASKS {
                return -EAGAIN;
            }
            let cidx = child_tid as usize;
            {
                let mut tbl = POSIX_LOCK.lock();
                ensure_task_init(&mut tbl.tasks[ptgid], ptgid);
                let parent_copy = tbl.tasks[ptgid];
                tbl.tasks[cidx] = parent_copy;
                tbl.tasks[cidx].inited = true;
                tbl.tasks[cidx].tgid = ptgid;
                tbl.tasks[cidx].tid_address = if (a1 & CLONE_CHILD_CLEARTID) != 0 { a4 } else { 0 };
            }
            if (a1 & CLONE_PARENT_SETTID) != 0 && a3 != 0 {
                let _ = write_user(a3, &(child_tid as i32));
            }
            if (a1 & CLONE_CHILD_SETTID) != 0 && a4 != 0 {
                let _ = write_user(a4, &(child_tid as i32));
            }
            child_tid as i64
        }
        57 | 58 => -ENOSYS,                                                            // fork, vfork
        59 => {                                                                        // execve (spawns + exits)
            let mut pbuf = [0u8; MAX_PATH];
            if read_user_cstr(a1, &mut pbuf).is_none() { return -EFAULT; }
            let new_tid = unsafe { px_spawn(pbuf.as_ptr()) };
            if new_tid < 0 { return -ENOENT; }
            unsafe { sched_exit_current(0) };
            0
        }
        60 => {                                                                        // exit (текущий поток)
            let tid = current_tid();
            let ctid_addr = {
                let tbl = POSIX_LOCK.lock();
                tbl.tasks[tid].tid_address
            };
            if ctid_addr != 0 {
                let _ = write_user(ctid_addr, &0i32);
                let mut tbl = POSIX_LOCK.lock();
                let _ = futex_wake_locked(&mut tbl, ctid_addr, 1);
            }
            unsafe { sched_exit_current(a1) };
            0
        }
        231 => { unsafe { sched_exit_group(a1) }; 0 }                                  // exit_group
        61 => {                                                                        // wait4
            let pid = a1 as i32;
            if pid <= 0 || (pid as usize) >= MAX_TASKS { return -ECHILD; }
            let code = unsafe { px_wait(pid) };
            if a2 != 0 {
                let status = ((code as i32) & 0xFF) << 8;
                let _ = write_user(a2, &status);
            }
            pid as i64
        }
        62 | 200 | 234 => {                                                            // kill, tkill, tgkill
            let target = if num == 234 { a2 as i32 } else { a1 as i32 };
            let sig = if num == 234 { a3 as usize } else { a2 as usize };
            if target < 0 || (target as usize) >= MAX_TASKS { return -ESRCH; }
            if sig >= MAX_SIGNALS { return -EINVAL; }
            if sig == 0 { return 0; }
            let mut tbl = POSIX_LOCK.lock();
            tbl.tasks[target as usize].sig_pending |= 1u64 << sig;
            0
        }
        63 => {                                                                        // uname
            let Some(out) = user_slice_mut(a1, 390) else { return -EFAULT; };
            for b in out.iter_mut() { *b = 0; }
            let fields: [&[u8]; 5] = [b"Pillarix", b"pillarix", b"6.0.0-pillarix", b"#1 SMP Pillarix OS", b"x86_64"];
            for (idx, val) in fields.iter().enumerate() {
                let off = idx * 65;
                let n = val.len().min(64);
                out[off..off + n].copy_from_slice(&val[..n]);
            }
            0
        }
        72 => {                                                                        // fcntl
            let fd = a1 as i64;
            if fd < 0 || (fd as usize) >= MAX_FDS { return -EBADF; }
            let tid = current_tid();
            match a2 {
                F_DUPFD => sys_posix_dup_common(fd, a3 as usize, false),
                F_DUPFD_CLOEXEC => sys_posix_dup_common(fd, a3 as usize, true),
                F_GETFD => {
                    let mut tbl = POSIX_LOCK.lock();
                    ensure_task_init(&mut tbl.tasks[tid], tid);
                    tbl.tasks[tid].fds[fd as usize].fd_flags as i64
                }
                F_SETFD => {
                    let mut tbl = POSIX_LOCK.lock();
                    ensure_task_init(&mut tbl.tasks[tid], tid);
                    tbl.tasks[tid].fds[fd as usize].fd_flags = a3 as u32;
                    0
                }
                F_GETFL => {
                    let mut tbl = POSIX_LOCK.lock();
                    ensure_task_init(&mut tbl.tasks[tid], tid);
                    tbl.tasks[tid].fds[fd as usize].flags as i64
                }
                F_SETFL => {
                    let mut tbl = POSIX_LOCK.lock();
                    ensure_task_init(&mut tbl.tasks[tid], tid);
                    tbl.tasks[tid].fds[fd as usize].flags = a3;
                    0
                }
                _ => 0,
            }
        }
        73 | 74 | 75 | 76 | 77 | 162 => 0,                                             // flock, fsync, fdatasync, truncate, ftruncate, sync
        79 => {                                                                        // getcwd
            let tid = current_tid();
            let (cwd, clen) = {
                let mut tbl = POSIX_LOCK.lock();
                ensure_task_init(&mut tbl.tasks[tid], tid);
                (tbl.tasks[tid].cwd, tbl.tasks[tid].cwd_len)
            };
            if a2 < (clen as u64 + 1) { return -ERANGE; }
            let Some(dst) = user_slice_mut(a1, clen as u64 + 1) else { return -EFAULT; };
            dst[..clen].copy_from_slice(&cwd[..clen]);
            dst[clen] = 0;
            a1 as i64
        }
        80 => {                                                                        // chdir
            let mut pbuf = [0u8; MAX_PATH];
            let Some(raw) = read_user_cstr(a1, &mut pbuf) else { return -EFAULT; };
            let mut resolved = [0u8; MAX_PATH];
            let rlen = match resolve_at(AT_FDCWD, raw, &mut resolved) {
                Ok(n) => n,
                Err(e) => return e,
            };
            if !ext4::ext4_is_dir(path_str(&resolved, rlen)) { return -ENOENT; }
            let tid = current_tid();
            let mut tbl = POSIX_LOCK.lock();
            tbl.tasks[tid].cwd = resolved;
            tbl.tasks[tid].cwd_len = rlen;
            0
        }
        81 => {                                                                        // fchdir
            let fd = a1 as i64;
            if fd < 0 || (fd as usize) >= MAX_FDS { return -EBADF; }
            let tid = current_tid();
            let mut tbl = POSIX_LOCK.lock();
            ensure_task_init(&mut tbl.tasks[tid], tid);
            let ent = tbl.tasks[tid].fds[fd as usize];
            if ent.kind != FdKind::Dir { return -ENOTDIR; }
            tbl.tasks[tid].cwd = ent.path;
            tbl.tasks[tid].cwd_len = ent.path_len;
            0
        }
        82 => sys_posix_rename(AT_FDCWD, a1, AT_FDCWD, a2),                            // rename
        83 => {                                                                        // mkdir
            let mut pbuf = [0u8; MAX_PATH];
            let Some(raw) = read_user_cstr(a1, &mut pbuf) else { return -EFAULT; };
            let mut resolved = [0u8; MAX_PATH];
            let rlen = match resolve_at(AT_FDCWD, raw, &mut resolved) {
                Ok(n) => n,
                Err(e) => return e,
            };
            let path = path_str(&resolved, rlen);
            if ext4::ext4_is_dir(path) { return -EEXIST; }
            let (dir, name) = ext4::ext4_split_path(path);
            if ext4::ext4_create_dir(dir, name) == 0 { 0 } else { -EACCES }
        }
        84 | 87 => {                                                                   // rmdir, unlink
            let mut pbuf = [0u8; MAX_PATH];
            let Some(raw) = read_user_cstr(a1, &mut pbuf) else { return -EFAULT; };
            let mut resolved = [0u8; MAX_PATH];
            let rlen = match resolve_at(AT_FDCWD, raw, &mut resolved) {
                Ok(n) => n,
                Err(e) => return e,
            };
            let r = ext4::ext4_remove(path_str(&resolved, rlen));
            if r == 0 { 0 } else if r == -21 { -ENOTEMPTY } else { -ENOENT }
        }
        85 => sys_posix_open(AT_FDCWD, a1, O_CREAT | O_WRONLY | O_TRUNC),              // creat
        86 | 88 => -EPERM,                                                             // link, symlink
        89 => sys_posix_readlink(AT_FDCWD, a1, a2, a3),                                // readlink
        90 | 91 | 92 | 93 | 94 => 0,                                                   // chmod, fchmod, chown, fchown, lchown
        95 => {                                                                        // umask
            let tid = current_tid();
            let mut tbl = POSIX_LOCK.lock();
            ensure_task_init(&mut tbl.tasks[tid], tid);
            let old = tbl.tasks[tid].umask;
            tbl.tasks[tid].umask = (a1 as u32) & 0o777;
            old as i64
        }
        96 => {                                                                        // gettimeofday
            let ticks = unsafe { sched_get_total_ticks() };
            let tv = Timeval {
                tv_sec: (ticks / 100) as i64,
                tv_usec: ((ticks % 100) * 10_000) as i64,
            };
            if a1 != 0 && !write_user(a1, &tv) { return -EFAULT; }
            0
        }
        97 => {                                                                        // getrlimit
            let tid = current_tid();
            let tbl = POSIX_LOCK.lock();
            let lim = if a1 == 7 { tbl.tasks[tid].rlimit_nofile } else { tbl.tasks[tid].rlimit_as };
            if write_user(a2, &lim) { 0 } else { -EFAULT }
        }
        98 => {                                                                        // getrusage
            let Some(out) = user_slice_mut(a2, 144) else { return -EFAULT; };
            for b in out.iter_mut() { *b = 0; }
            0
        }
        99 => {                                                                        // sysinfo
            let ticks = unsafe { sched_get_total_ticks() };
            let info = SysInfo {
                uptime: (ticks / 100) as i64,
                loads: [0, 0, 0],
                totalram: 512 * 1024 * 1024,
                freeram: 384 * 1024 * 1024,
                sharedram: 4 * 1024 * 1024,
                bufferram: 16 * 1024 * 1024,
                totalswap: 0,
                freeswap: 0,
                procs: unsafe { smp_cpu_count() }.max(1) as u16,
                pad: 0,
                totalhigh: 0,
                freehigh: 0,
                mem_unit: 1,
            };
            if write_user(a1, &info) { 0 } else { -EFAULT }
        }
        100 => {                                                                       // times
            let ticks = unsafe { sched_get_total_ticks() } as i64;
            let t = Tms { tms_utime: ticks, tms_stime: 0, tms_cutime: 0, tms_cstime: 0 };
            if a1 != 0 && !write_user(a1, &t) { return -EFAULT; }
            ticks
        }
        102 => POSIX_LOCK.lock().tasks[current_tid()].uid as i64,                      // getuid
        104 => POSIX_LOCK.lock().tasks[current_tid()].gid as i64,                      // getgid
        105 => { POSIX_LOCK.lock().tasks[current_tid()].uid = a1 as u32; 0 }           // setuid
        106 => { POSIX_LOCK.lock().tasks[current_tid()].gid = a1 as u32; 0 }           // setgid
        107 => POSIX_LOCK.lock().tasks[current_tid()].euid as i64,                     // geteuid
        108 => POSIX_LOCK.lock().tasks[current_tid()].egid as i64,                     // getegid
        109 => {                                                                       // setpgid
            let target = if a1 == 0 { current_tid() } else { a1 as usize };
            if target >= MAX_TASKS { return -ESRCH; }
            POSIX_LOCK.lock().tasks[target].pgid = if a2 == 0 { target as i32 } else { a2 as i32 };
            0
        }
        110 => POSIX_LOCK.lock().tasks[current_tid()].ppid as i64,                     // getppid
        111 => POSIX_LOCK.lock().tasks[current_tid()].pgid as i64,                     // getpgrp
        112 => {                                                                       // setsid
            let tid = current_tid();
            let mut tbl = POSIX_LOCK.lock();
            tbl.tasks[tid].sid = tid as i32;
            tbl.tasks[tid].pgid = tid as i32;
            tid as i64
        }
        113 | 114 => 0,                                                                // setreuid, setregid
        121 => {                                                                       // getpgid
            let target = if a1 == 0 { current_tid() } else { a1 as usize };
            if target >= MAX_TASKS { return -ESRCH; }
            POSIX_LOCK.lock().tasks[target].pgid as i64
        }
        124 => {                                                                       // getsid
            let target = if a1 == 0 { current_tid() } else { a1 as usize };
            if target >= MAX_TASKS { return -ESRCH; }
            POSIX_LOCK.lock().tasks[target].sid as i64
        }
        131 | 157 | 160 => 0,                                                          // sigaltstack, prctl, setrlimit
        137 | 138 => {                                                                 // statfs, fstatfs
            let sfs = LinuxStatFs {
                f_type: 0xEF53,
                f_bsize: 4096,
                f_blocks: 65536,
                f_bfree: 49152,
                f_bavail: 49152,
                f_files: 16384,
                f_ffree: 15000,
                f_fsid: [1, 0],
                f_namelen: 255,
                f_frsize: 4096,
                f_flags: 0,
                f_spare: [0; 4],
            };
            if write_user(a2, &sfs) { 0 } else { -EFAULT }
        }
        158 => match a1 {                                                              // arch_prctl
            ARCH_SET_FS => { unsafe { sched_set_current_fs_base(a2) }; 0 }
            ARCH_GET_FS => {
                let val = unsafe { sched_get_current_fs_base() };
                if write_user(a2, &val) { 0 } else { -EFAULT }
            }
            _ => -EINVAL,
        },
        201 => {                                                                       // time
            let secs = (unsafe { sched_get_total_ticks() } / 100) as i64;
            if a1 != 0 { let _ = write_user(a1, &secs); }
            secs
        }
        202 => {                                                                       // futex
            let op = a2 & 0x7F;
            if op == FUTEX_WAIT || op == FUTEX_WAIT_BITSET {
                let tid = current_tid();
                let timeout_ticks = if a4 != 0 {
                    let Some(ts) = read_user::<Timespec>(a4) else { return -EFAULT; };
                    let ms = (ts.tv_sec.max(0) as u64) * 1000 + (ts.tv_nsec.max(0) as u64) / 1_000_000;
                    Some((ms + 9) / 10)
                } else {
                    None
                };
                let start = unsafe { sched_get_total_ticks() };
                loop {
                    {
                        let mut tbl = POSIX_LOCK.lock();
                        let Some(cur) = read_user::<u32>(a1) else { return -EFAULT; };
                        if cur != a3 as u32 {
                            tbl.futex_waiters[tid] = FutexWaiter::empty();
                            return -EAGAIN;
                        }
                        tbl.futex_waiters[tid] = FutexWaiter { used: true, uaddr: a1 };
                        unsafe { sched_prepare_block_current() };
                    }
                    unsafe { sched_block_current() };

                    let woken = {
                        let tbl = POSIX_LOCK.lock();
                        !tbl.futex_waiters[tid].used
                    };
                    if woken {
                        return 0;
                    }
                    if let Some(limit) = timeout_ticks {
                        if unsafe { sched_get_total_ticks() }.saturating_sub(start) >= limit {
                            let mut tbl = POSIX_LOCK.lock();
                            tbl.futex_waiters[tid] = FutexWaiter::empty();
                            return -ETIMEDOUT;
                        }
                    }
                }
            } else if op == FUTEX_WAKE || op == FUTEX_WAKE_BITSET {
                let mut tbl = POSIX_LOCK.lock();
                futex_wake_locked(&mut tbl, a1, a3 as usize)
            } else {
                -ENOSYS
            }
        }
        217 => {                                                                       // getdents64
            let fd = a1 as i64;
            if fd < 0 || (fd as usize) >= MAX_FDS { return -EBADF; }
            let Some(out) = user_slice_mut(a2, a3) else { return -EFAULT; };
            let tid = current_tid();
            let ent = {
                let mut tbl = POSIX_LOCK.lock();
                ensure_task_init(&mut tbl.tasks[tid], tid);
                tbl.tasks[tid].fds[fd as usize]
            };
            if ent.kind != FdKind::Dir { return -ENOTDIR; }
            let mut tbl = POSIX_LOCK.lock();
            let dir_path = path_str(&ent.path, ent.path_len);
            let cnt = ext4::ext4_list_dir(dir_path, &mut tbl.dir_items);
            if cnt <= 0 || ent.offset >= cnt as usize { return 0; }
            let mut pos = 0usize;
            let mut idx = ent.offset;
            while idx < cnt as usize {
                let nlen = tbl.dir_items[idx].name.iter().position(|&b| b == 0).unwrap_or(0);
                let reclen = (19 + nlen + 1 + 7) & !7;
                if pos + reclen > out.len() { break; }
                let ino = (idx + 1) as u64;
                let d_off = (idx + 1) as i64;
                let d_type = if tbl.dir_items[idx].file_type == 2 { 4u8 } else { 8u8 };
                out[pos..pos + 8].copy_from_slice(&ino.to_le_bytes());
                out[pos + 8..pos + 16].copy_from_slice(&d_off.to_le_bytes());
                out[pos + 16..pos + 18].copy_from_slice(&(reclen as u16).to_le_bytes());
                out[pos + 18] = d_type;
                out[pos + 19..pos + 19 + nlen].copy_from_slice(&tbl.dir_items[idx].name[..nlen]);
                for z in (pos + 19 + nlen)..(pos + reclen) { out[z] = 0; }
                pos += reclen;
                idx += 1;
            }
            tbl.tasks[tid].fds[fd as usize].offset = idx;
            pos as i64
        }
        218 => {                                                                       // set_tid_address
            let tid = current_tid();
            POSIX_LOCK.lock().tasks[tid].tid_address = a1;
            tid as i64
        }
        228 => {                                                                       // clock_gettime
            let ticks = unsafe { sched_get_total_ticks() };
            let ts = Timespec {
                tv_sec: (ticks / 100) as i64,
                tv_nsec: ((ticks % 100) * 10_000_000) as i64,
            };
            if write_user(a2, &ts) { 0 } else { -EFAULT }
        }
        229 => {                                                                       // clock_getres
            let ts = Timespec { tv_sec: 0, tv_nsec: 10_000_000 };
            if a2 != 0 && !write_user(a2, &ts) { return -EFAULT; }
            0
        }
        230 => {                                                                       // clock_nanosleep
            let Some(ts) = read_user::<Timespec>(a3) else { return -EFAULT; };
            let ms = (ts.tv_sec.max(0) as u64) * 1000 + (ts.tv_nsec.max(0) as u64) / 1_000_000;
            let ticks_wait = (ms + 9) / 10;
            let start = unsafe { sched_get_total_ticks() };
            while unsafe { sched_get_total_ticks() }.saturating_sub(start) < ticks_wait {
                unsafe { sched_yield() };
            }
            0
        }
        257 => sys_posix_open(a1 as i64, a2, a3),                                      // openat
        258 => {                                                                       // mkdirat
            let mut pbuf = [0u8; MAX_PATH];
            let Some(raw) = read_user_cstr(a2, &mut pbuf) else { return -EFAULT; };
            let mut resolved = [0u8; MAX_PATH];
            let rlen = match resolve_at(a1 as i64, raw, &mut resolved) {
                Ok(n) => n,
                Err(e) => return e,
            };
            let path = path_str(&resolved, rlen);
            if ext4::ext4_is_dir(path) { return -EEXIST; }
            let (dir, name) = ext4::ext4_split_path(path);
            if ext4::ext4_create_dir(dir, name) == 0 { 0 } else { -EACCES }
        }
        260 | 268 | 280 => 0,                                                          // fchownat, fchmodat, utimensat
        262 => {                                                                       // newfstatat
            let mut pbuf = [0u8; MAX_PATH];
            let Some(raw) = read_user_cstr(a2, &mut pbuf) else { return -EFAULT; };
            let mut resolved = [0u8; MAX_PATH];
            let rlen = match resolve_at(a1 as i64, raw, &mut resolved) {
                Ok(n) => n,
                Err(e) => return e,
            };
            let mut st = unsafe { core::mem::zeroed::<LinuxStat>() };
            let r = fill_stat_for_path(path_str(&resolved, rlen), &mut st);
            if r < 0 { return r; }
            if !write_user(a3, &st) { -EFAULT } else { 0 }
        }
        263 => {                                                                       // unlinkat
            let mut pbuf = [0u8; MAX_PATH];
            let Some(raw) = read_user_cstr(a2, &mut pbuf) else { return -EFAULT; };
            let mut resolved = [0u8; MAX_PATH];
            let rlen = match resolve_at(a1 as i64, raw, &mut resolved) {
                Ok(n) => n,
                Err(e) => return e,
            };
            let path = path_str(&resolved, rlen);
            if (a3 & AT_REMOVEDIR) != 0 && !ext4::ext4_is_dir(path) { return -ENOTDIR; }
            let r = ext4::ext4_remove(path);
            if r == 0 { 0 } else if r == -21 { -ENOTEMPTY } else { -ENOENT }
        }
        264 => sys_posix_rename(a1 as i64, a2, a3 as i64, a4),                         // renameat
        267 => sys_posix_readlink(a1 as i64, a2, a3, a4),                              // readlinkat
        269 => {                                                                       // faccessat
            let mut pbuf = [0u8; MAX_PATH];
            let Some(raw) = read_user_cstr(a2, &mut pbuf) else { return -EFAULT; };
            let mut resolved = [0u8; MAX_PATH];
            let rlen = match resolve_at(a1 as i64, raw, &mut resolved) {
                Ok(n) => n,
                Err(e) => return e,
            };
            let path = path_str(&resolved, rlen);
            if ext4::ext4_is_dir(path) || ext4::ext4_find_inode_by_path(path).is_some() { 0 } else { -ENOENT }
        }
        271 => sys_posix_poll(a1, a2, 0),                                              // ppoll
        292 => {                                                                       // dup3
            let oldfd = a1 as i64;
            let newfd = a2 as i64;
            if oldfd == newfd { return -EINVAL; }
            if oldfd < 0 || newfd < 0 || (oldfd as usize) >= MAX_FDS || (newfd as usize) >= MAX_FDS {
                return -EBADF;
            }
            let tid = current_tid();
            let mut tbl = POSIX_LOCK.lock();
            ensure_task_init(&mut tbl.tasks[tid], tid);
            let mut ent = tbl.tasks[tid].fds[oldfd as usize];
            if ent.kind == FdKind::Empty { return -EBADF; }
            let _ = close_fd_locked(&mut tbl, tid, newfd as usize);
            ent.fd_flags = if (a3 & O_CLOEXEC) != 0 { FD_CLOEXEC } else { 0 };
            tbl.tasks[tid].fds[newfd as usize] = ent;
            newfd
        }
        284 => sys_posix_eventfd(a1, 0),                                               // eventfd
        290 => sys_posix_eventfd(a1, a2),                                              // eventfd2
        293 => sys_posix_pipe(a1, a2),                                                 // pipe2
        302 => {                                                                       // prlimit64
            let tid = current_tid();
            let mut tbl = POSIX_LOCK.lock();
            ensure_task_init(&mut tbl.tasks[tid], tid);
            if a4 != 0 {
                let lim = if a2 == 7 { tbl.tasks[tid].rlimit_nofile } else { tbl.tasks[tid].rlimit_as };
                if !write_user(a4, &lim) { return -EFAULT; }
            }
            if a3 != 0 {
                let Some(lim) = read_user::<[u64; 2]>(a3) else { return -EFAULT; };
                if a2 == 7 { tbl.tasks[tid].rlimit_nofile = lim; }
                else { tbl.tasks[tid].rlimit_as = lim; }
            }
            0
        }
        273 => 0,                                                                      // set_robust_list
        204 | 274 | 332 | 334 => -ENOSYS,                                              // sched_getaffinity, get_robust_list, statx, rseq
        318 => {                                                                       // getrandom
            let Some(out) = user_slice_mut(a1, a2) else { return -EFAULT; };
            let mut tbl = POSIX_LOCK.lock();
            let mut seed = tbl.rng_seed ^ unsafe { sched_get_total_ticks() };
            for b in out.iter_mut() {
                seed ^= seed << 13;
                seed ^= seed >> 7;
                seed ^= seed << 17;
                *b = (seed & 0xFF) as u8;
            }
            tbl.rng_seed = seed;
            out.len() as i64
        }
        _ => {
            dbg_str("[posix] UNIMPL sys=");
            dbg_hex(num);
            dbg_putc(b'\n');
            -ENOSYS
        }
    }
}

#[no_mangle]
pub unsafe extern "C" fn memmove(dst: *mut u8, src: *const u8, n: usize) -> *mut u8 {
    if (dst as usize) < (src as usize) {
        let mut i = 0;
        while i < n {
            core::ptr::write_volatile(dst.add(i), core::ptr::read_volatile(src.add(i)));
            i += 1;
        }
    } else if (dst as usize) > (src as usize) {
        let mut i = n;
        while i > 0 {
            i -= 1;
            core::ptr::write_volatile(dst.add(i), core::ptr::read_volatile(src.add(i)));
        }
    }
    dst
}
