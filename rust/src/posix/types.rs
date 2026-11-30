use crate::sync::IrqSpinlock;
use super::arena::{DynVec, SlotArena};
use super::constants::*;

#[repr(C)]
#[derive(Copy, Clone)]
pub(in crate::posix) struct IoVec {
    pub(in crate::posix) iov_base: u64,
    pub(in crate::posix) iov_len: u64,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub(in crate::posix) struct PollFd {
    pub(in crate::posix) fd: i32,
    pub(in crate::posix) events: i16,
    pub(in crate::posix) revents: i16,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub(in crate::posix) struct LinuxStat {
    pub(in crate::posix) st_dev: u64,
    pub(in crate::posix) st_ino: u64,
    pub(in crate::posix) st_nlink: u64,
    pub(in crate::posix) st_mode: u32,
    pub(in crate::posix) st_uid: u32,
    pub(in crate::posix) st_gid: u32,
    pub(in crate::posix) __pad0: u32,
    pub(in crate::posix) st_rdev: u64,
    pub(in crate::posix) st_size: i64,
    pub(in crate::posix) st_blksize: i64,
    pub(in crate::posix) st_blocks: i64,
    pub(in crate::posix) st_atime: i64,
    pub(in crate::posix) st_atime_nsec: i64,
    pub(in crate::posix) st_mtime: i64,
    pub(in crate::posix) st_mtime_nsec: i64,
    pub(in crate::posix) st_ctime: i64,
    pub(in crate::posix) st_ctime_nsec: i64,
    pub(in crate::posix) __unused: [i64; 3],
}

#[repr(C)]
#[derive(Copy, Clone)]
pub(in crate::posix) struct LinuxStatFs {
    pub(in crate::posix) f_type: i64,
    pub(in crate::posix) f_bsize: i64,
    pub(in crate::posix) f_blocks: u64,
    pub(in crate::posix) f_bfree: u64,
    pub(in crate::posix) f_bavail: u64,
    pub(in crate::posix) f_files: u64,
    pub(in crate::posix) f_ffree: u64,
    pub(in crate::posix) f_fsid: [i32; 2],
    pub(in crate::posix) f_namelen: i64,
    pub(in crate::posix) f_frsize: i64,
    pub(in crate::posix) f_flags: i64,
    pub(in crate::posix) f_spare: [i64; 4],
}

#[repr(C)]
#[derive(Copy, Clone)]
pub(in crate::posix) struct Timespec {
    pub(in crate::posix) tv_sec: i64,
    pub(in crate::posix) tv_nsec: i64,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub(in crate::posix) struct Timeval {
    pub(in crate::posix) tv_sec: i64,
    pub(in crate::posix) tv_usec: i64,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub(in crate::posix) struct WinSize {
    pub(in crate::posix) ws_row: u16,
    pub(in crate::posix) ws_col: u16,
    pub(in crate::posix) ws_xpixel: u16,
    pub(in crate::posix) ws_ypixel: u16,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub(in crate::posix) struct SigAction {
    pub(in crate::posix) sa_handler: u64,
    pub(in crate::posix) sa_flags: u64,
    pub(in crate::posix) sa_restorer: u64,
    pub(in crate::posix) sa_mask: u64,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub(in crate::posix) struct SysInfo {
    pub(in crate::posix) uptime: i64,
    pub(in crate::posix) loads: [u64; 3],
    pub(in crate::posix) totalram: u64,
    pub(in crate::posix) freeram: u64,
    pub(in crate::posix) sharedram: u64,
    pub(in crate::posix) bufferram: u64,
    pub(in crate::posix) totalswap: u64,
    pub(in crate::posix) freeswap: u64,
    pub(in crate::posix) procs: u16,
    pub(in crate::posix) pad: u16,
    pub(in crate::posix) totalhigh: u64,
    pub(in crate::posix) freehigh: u64,
    pub(in crate::posix) mem_unit: u32,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub(in crate::posix) struct Tms {
    pub(in crate::posix) tms_utime: i64,
    pub(in crate::posix) tms_stime: i64,
    pub(in crate::posix) tms_cutime: i64,
    pub(in crate::posix) tms_cstime: i64,
}

#[derive(Copy, Clone, Eq, PartialEq)]
pub(in crate::posix) enum FdKind {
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
    MemFd,
    UnixSock,
}

#[derive(Copy, Clone)]
pub(in crate::posix) struct FdEntry {
    pub(in crate::posix) kind: FdKind,
    pub(in crate::posix) flags: u64,
    pub(in crate::posix) fd_flags: u32,
    pub(in crate::posix) offset: usize,
    pub(in crate::posix) aux_id: usize,
    pub(in crate::posix) path_len: usize,
    pub(in crate::posix) path: [u8; MAX_PATH],
}

impl FdEntry {
    pub(in crate::posix) const fn empty() -> Self {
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
pub(in crate::posix) struct PipeChan {
    pub(in crate::posix) used: bool,
    pub(in crate::posix) readers: u16,
    pub(in crate::posix) writers: u16,
    pub(in crate::posix) head: usize,
    pub(in crate::posix) tail: usize,
    pub(in crate::posix) len: usize,
    pub(in crate::posix) buf: [u8; PIPE_BUF_SIZE],
}

impl PipeChan {
    pub(in crate::posix) const fn empty() -> Self {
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
pub(in crate::posix) struct PtyPair {
    pub(in crate::posix) used: bool,
    pub(in crate::posix) locked: bool,
    pub(in crate::posix) fg_pgid: i32,
    pub(in crate::posix) termios: [u8; 60],
    pub(in crate::posix) winsize: WinSize,
    pub(in crate::posix) m2s_head: usize,
    pub(in crate::posix) m2s_tail: usize,
    pub(in crate::posix) m2s_len: usize,
    pub(in crate::posix) m2s: [u8; PTY_BUF_SIZE],
    pub(in crate::posix) s2m_head: usize,
    pub(in crate::posix) s2m_tail: usize,
    pub(in crate::posix) s2m_len: usize,
    pub(in crate::posix) s2m: [u8; PTY_BUF_SIZE],
}

impl PtyPair {
    pub(in crate::posix) const fn empty() -> Self {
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

    pub(in crate::posix) fn init_defaults(&mut self) {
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

    pub(in crate::posix) fn is_canonical(&self) -> bool {
        let lflag = u32::from_le_bytes([
            self.termios[12],
            self.termios[13],
            self.termios[14],
            self.termios[15],
        ]);
        (lflag & 2) != 0
    }

    pub(in crate::posix) fn is_echo(&self) -> bool {
        let lflag = u32::from_le_bytes([
            self.termios[12],
            self.termios[13],
            self.termios[14],
            self.termios[15],
        ]);
        (lflag & 8) != 0
    }

    pub(in crate::posix) fn push_m2s(&mut self, b: u8) -> bool {
        if self.m2s_len >= PTY_BUF_SIZE {
            return false;
        }
        self.m2s[self.m2s_head] = b;
        self.m2s_head = (self.m2s_head + 1) % PTY_BUF_SIZE;
        self.m2s_len += 1;
        true
    }

    pub(in crate::posix) fn pop_m2s(&mut self) -> Option<u8> {
        if self.m2s_len == 0 {
            return None;
        }
        let b = self.m2s[self.m2s_tail];
        self.m2s_tail = (self.m2s_tail + 1) % PTY_BUF_SIZE;
        self.m2s_len -= 1;
        Some(b)
    }

    pub(in crate::posix) fn push_s2m(&mut self, b: u8) -> bool {
        if self.s2m_len >= PTY_BUF_SIZE {
            return false;
        }
        self.s2m[self.s2m_head] = b;
        self.s2m_head = (self.s2m_head + 1) % PTY_BUF_SIZE;
        self.s2m_len += 1;
        true
    }

    pub(in crate::posix) fn pop_s2m(&mut self) -> Option<u8> {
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
pub(in crate::posix) struct EventFdState {
    pub(in crate::posix) used: bool,
    pub(in crate::posix) refs: u16,
    pub(in crate::posix) counter: u64,
    pub(in crate::posix) semaphore: bool,
}

impl EventFdState {
    pub(in crate::posix) const fn empty() -> Self {
        Self { used: false, refs: 0, counter: 0, semaphore: false }
    }
}

#[derive(Copy, Clone)]
pub(in crate::posix) struct MemFdState {
    pub(in crate::posix) used: bool,
    pub(in crate::posix) refs: u16,
    pub(in crate::posix) raw_ptr: usize,
    pub(in crate::posix) aligned_ptr: usize,
    pub(in crate::posix) size: usize,
    pub(in crate::posix) cap: usize,
}

impl MemFdState {
    pub(in crate::posix) const fn empty() -> Self {
        Self { used: false, refs: 0, raw_ptr: 0, aligned_ptr: 0, size: 0, cap: 0 }
    }
}

#[derive(Copy, Clone, PartialEq, Eq)]
pub(in crate::posix) enum UnixSockState {
    Free,
    Unbound,
    Bound,
    Listening,
    Connected,
}

#[derive(Copy, Clone)]
pub(in crate::posix) struct UnixSock {
    pub(in crate::posix) used: bool,
    pub(in crate::posix) refs: u16,
    pub(in crate::posix) state: UnixSockState,
    pub(in crate::posix) peer: usize,
    pub(in crate::posix) peer_closed: bool,
    pub(in crate::posix) shut_rd: bool,
    pub(in crate::posix) shut_wr: bool,
    pub(in crate::posix) sun_path_len: usize,
    pub(in crate::posix) sun_path: [u8; 108],
    pub(in crate::posix) rx_head: usize,
    pub(in crate::posix) rx_tail: usize,
    pub(in crate::posix) rx_len: usize,
    pub(in crate::posix) rx_buf: [u8; UNIX_BUF_SIZE],
    pub(in crate::posix) accept_queue: [usize; UNIX_MAX_PENDING],
    pub(in crate::posix) accept_len: usize,
    pub(in crate::posix) passed_fds: [FdEntry; UNIX_MAX_PASS_FDS],
    pub(in crate::posix) passed_len: usize,
}

impl UnixSock {
    pub(in crate::posix) const fn empty() -> Self {
        Self {
            used: false,
            refs: 0,
            state: UnixSockState::Free,
            peer: usize::MAX,
            peer_closed: false,
            shut_rd: false,
            shut_wr: false,
            sun_path_len: 0,
            sun_path: [0; 108],
            rx_head: 0,
            rx_tail: 0,
            rx_len: 0,
            rx_buf: [0; UNIX_BUF_SIZE],
            accept_queue: [0; UNIX_MAX_PENDING],
            accept_len: 0,
            passed_fds: [FdEntry::empty(); UNIX_MAX_PASS_FDS],
            passed_len: 0,
        }
    }

    pub(in crate::posix) fn reset_active(&mut self) {
        *self = Self::empty();
        self.used = true;
        self.refs = 1;
        self.state = UnixSockState::Unbound;
    }

    pub(in crate::posix) fn push_rx(&mut self, b: u8) -> bool {
        if self.rx_len >= UNIX_BUF_SIZE {
            return false;
        }
        self.rx_buf[self.rx_head] = b;
        self.rx_head = (self.rx_head + 1) % UNIX_BUF_SIZE;
        self.rx_len += 1;
        true
    }

    pub(in crate::posix) fn pop_rx(&mut self) -> Option<u8> {
        if self.rx_len == 0 {
            return None;
        }
        let b = self.rx_buf[self.rx_tail];
        self.rx_tail = (self.rx_tail + 1) % UNIX_BUF_SIZE;
        self.rx_len -= 1;
        Some(b)
    }
}

#[repr(C)]
#[derive(Copy, Clone)]
pub(in crate::posix) struct LinuxMsgHdr {
    pub(in crate::posix) msg_name: u64,
    pub(in crate::posix) msg_namelen: u32,
    pub(in crate::posix) __pad1: u32,
    pub(in crate::posix) msg_iov: u64,
    pub(in crate::posix) msg_iovlen: u64,
    pub(in crate::posix) msg_control: u64,
    pub(in crate::posix) msg_controllen: u64,
    pub(in crate::posix) msg_flags: i32,
    pub(in crate::posix) __pad2: i32,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub(in crate::posix) struct LinuxCMsgHdr {
    pub(in crate::posix) cmsg_len: u64,
    pub(in crate::posix) cmsg_level: i32,
    pub(in crate::posix) cmsg_type: i32,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub(in crate::posix) struct SockAddrUn {
    pub(in crate::posix) sun_family: u16,
    pub(in crate::posix) sun_path: [u8; 108],
}

#[derive(Copy, Clone)]
pub(in crate::posix) struct VmRegion {
    pub(in crate::posix) used: bool,
    pub(in crate::posix) start: u64,
    pub(in crate::posix) len: u64,
}

impl VmRegion {
    pub(in crate::posix) const fn empty() -> Self {
        Self { used: false, start: 0, len: 0 }
    }
}

pub(in crate::posix) struct TaskPosix {
    pub(in crate::posix) inited: bool,
    pub(in crate::posix) tgid: usize,
    pub(in crate::posix) ppid: i32,
    pub(in crate::posix) pgid: i32,
    pub(in crate::posix) sid: i32,
    pub(in crate::posix) uid: u32,
    pub(in crate::posix) euid: u32,
    pub(in crate::posix) gid: u32,
    pub(in crate::posix) egid: u32,
    pub(in crate::posix) umask: u32,
    pub(in crate::posix) cwd_len: usize,
    pub(in crate::posix) cwd: [u8; MAX_PATH],
    pub(in crate::posix) brk_cur: u64,
    pub(in crate::posix) brk_min: u64,
    pub(in crate::posix) brk_max: u64,
    pub(in crate::posix) termios: [u8; 60],
    pub(in crate::posix) sig_mask: u64,
    pub(in crate::posix) sig_pending: u64,
    pub(in crate::posix) sig_actions: [SigAction; MAX_SIGNALS],
    pub(in crate::posix) tid_address: u64,
    pub(in crate::posix) rlimit_nofile: [u64; 2],
    pub(in crate::posix) rlimit_as: [u64; 2],
    pub(in crate::posix) vm_regions: DynVec<VmRegion>,
    pub(in crate::posix) fds: DynVec<FdEntry>,
}

unsafe impl Send for TaskPosix {}
unsafe impl Sync for TaskPosix {}

impl TaskPosix {
    pub(in crate::posix) fn new() -> Self {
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
            rlimit_nofile: [DEFAULT_NOFILE_SOFT, DEFAULT_NOFILE_HARD],
            rlimit_as: [128 * 1024 * 1024, 128 * 1024 * 1024],
            vm_regions: DynVec::new(),
            fds: DynVec::new(),
        }
    }

    pub(in crate::posix) fn reset(&mut self, tid: usize) {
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
        self.rlimit_nofile = [DEFAULT_NOFILE_SOFT, DEFAULT_NOFILE_HARD];
        self.rlimit_as = [2 * 1024 * 1024, 2 * 1024 * 1024];
        for b in self.termios.iter_mut() {
            *b = 0;
        }
        self.termios[0..4].copy_from_slice(&0x0500u32.to_le_bytes());
        self.termios[4..8].copy_from_slice(&0x0005u32.to_le_bytes());
        self.termios[12..16].copy_from_slice(&0x000Bu32.to_le_bytes());
        self.vm_regions.clear();
        let _ = self.fds.ensure_len(INITIAL_FDS, FdEntry::empty());
        for fd in self.fds.as_mut_slice().iter_mut() {
            *fd = FdEntry::empty();
        }
        if let Some(f0) = self.fds.get_mut(0) { f0.kind = FdKind::Stdin; }
        if let Some(f1) = self.fds.get_mut(1) { f1.kind = FdKind::Stdout; }
        if let Some(f2) = self.fds.get_mut(2) { f2.kind = FdKind::Stderr; }
    }

    #[inline]
    pub(in crate::posix) fn fd_len(&self) -> usize {
        self.fds.len()
    }

    #[inline]
    pub(in crate::posix) fn fd_get(&self, fd: usize) -> Option<FdEntry> {
        self.fds.get(fd).copied()
    }

    #[inline]
    pub(in crate::posix) fn fd_get_mut(&mut self, fd: usize) -> Option<&mut FdEntry> {
        self.fds.get_mut(fd)
    }

    pub(in crate::posix) fn fd_ensure(&mut self, fd: usize) -> bool {
        if fd as u64 >= self.rlimit_nofile[1] {
            return false;
        }
        self.fds.ensure_len(fd + 1, FdEntry::empty())
    }

    pub(in crate::posix) fn copy_meta_from(&mut self, src: &TaskPosix) {
        self.ppid = src.ppid;
        self.pgid = src.pgid;
        self.sid = src.sid;
        self.uid = src.uid;
        self.euid = src.euid;
        self.gid = src.gid;
        self.egid = src.egid;
        self.umask = src.umask;
        self.cwd_len = src.cwd_len;
        self.cwd = src.cwd;
        self.brk_cur = src.brk_cur;
        self.brk_min = src.brk_min;
        self.brk_max = src.brk_max;
        self.termios = src.termios;
        self.sig_mask = src.sig_mask;
        self.sig_pending = 0;
        self.sig_actions = src.sig_actions;
        self.tid_address = 0;
        self.rlimit_nofile = src.rlimit_nofile;
        self.rlimit_as = src.rlimit_as;
        self.vm_regions.clear();
        for &r in src.vm_regions.as_slice() {
            if r.used {
                let _ = self.vm_regions.push(r);
            }
        }
        let _ = self.fds.ensure_len(src.fds.len(), FdEntry::empty());
        for (i, &ent) in src.fds.as_slice().iter().enumerate() {
            if let Some(dst) = self.fds.get_mut(i) {
                *dst = ent;
            }
        }
    }

    pub(in crate::posix) fn is_canonical(&self) -> bool {
        let lflag = u32::from_le_bytes([
            self.termios[12],
            self.termios[13],
            self.termios[14],
            self.termios[15],
        ]);
        (lflag & 2) != 0
    }
}

fn init_task_zeroed(t: &mut TaskPosix) {
    t.pgid = 1;
    t.sid = 1;
    t.umask = 0o022;
    t.cwd_len = 1;
    t.cwd[0] = b'/';
    t.rlimit_nofile = [DEFAULT_NOFILE_SOFT, DEFAULT_NOFILE_HARD];
    t.rlimit_as = [128 * 1024 * 1024, 128 * 1024 * 1024];
}
fn init_pipe_zeroed(_: &mut PipeChan) {}
fn init_eventfd_zeroed(_: &mut EventFdState) {}
fn init_pty_zeroed(p: &mut PtyPair) {
    p.locked = true;
    p.fg_pgid = 1;
    p.winsize = WinSize { ws_row: 36, ws_col: 120, ws_xpixel: 1200, ws_ypixel: 720 };
}
fn init_memfd_zeroed(_: &mut MemFdState) {}
fn init_unix_sock_zeroed(s: &mut UnixSock) {
    s.state = UnixSockState::Free;
    s.peer = usize::MAX;
}

pub(in crate::posix) static TASKS: SlotArena<TaskPosix> = SlotArena::new(init_task_zeroed);
pub(in crate::posix) static PIPES: SlotArena<PipeChan> = SlotArena::new(init_pipe_zeroed);
pub(in crate::posix) static EVENTFDS: SlotArena<EventFdState> = SlotArena::new(init_eventfd_zeroed);
pub(in crate::posix) static PTYS: SlotArena<PtyPair> = SlotArena::new(init_pty_zeroed);
pub(in crate::posix) static MEMFDS: SlotArena<MemFdState> = SlotArena::new(init_memfd_zeroed);
pub(in crate::posix) static UNIX_SOCKS: SlotArena<UnixSock> = SlotArena::new(init_unix_sock_zeroed);
pub(in crate::posix) static UNIX_ALLOC_LOCK: IrqSpinlock<()> = IrqSpinlock::new(());
