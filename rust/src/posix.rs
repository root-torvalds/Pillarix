use core::mem::size_of;

use crate::ext4;
use crate::ext4::types::Ext4DirItem;
use crate::ffi::{
    kbd_wait_char, sched_current_tid, sched_current_user_bounds, sched_exit_current,
    sched_get_current_fs_base, sched_get_total_ticks, sched_set_current_fs_base, sched_yield,
    user_ptr_ok,
};
use crate::sync::IrqSpinlock;
use crate::syscall::sys_write;

const MAX_TASKS: usize = 32;
const MAX_FDS: usize = 32;
const MAX_PATH: usize = 256;
const FILE_IO_BUF: usize = 256 * 1024;

// Linux errno (отрицательные при возврате)
const EPERM: i64 = 1;
const ENOENT: i64 = 2;
const EBADF: i64 = 9;
const EACCES: i64 = 13;
const EFAULT: i64 = 14;
const EEXIST: i64 = 17;
const ENOTDIR: i64 = 20;
const EISDIR: i64 = 21;
const EINVAL: i64 = 22;
const EMFILE: i64 = 24;
const ENOTTY: i64 = 25;
const ENOSYS: i64 = 38;
const ENOTEMPTY: i64 = 39;

// open flags
const O_ACCMODE: u64 = 3;
const O_RDONLY: u64 = 0;
const O_CREAT: u64 = 0o100;
const O_TRUNC: u64 = 0o1000;
const O_APPEND: u64 = 0o2000;
const O_DIRECTORY: u64 = 0o200000;

const AT_FDCWD: i64 = -100;

// lseek whence
const SEEK_SET: i64 = 0;
const SEEK_CUR: i64 = 1;
const SEEK_END: i64 = 2;

// arch_prctl
const ARCH_SET_FS: u64 = 0x1002;
const ARCH_GET_FS: u64 = 0x1003;

// ioctl
const TCGETS: u64 = 0x5401;
const TIOCGWINSZ: u64 = 0x5413;

#[repr(C)]
#[derive(Copy, Clone)]
struct IoVec {
    iov_base: u64,
    iov_len: u64,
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
struct Timespec {
    tv_sec: i64,
    tv_nsec: i64,
}

#[repr(C)]
#[derive(Copy, Clone)]
struct WinSize {
    ws_row: u16,
    ws_col: u16,
    ws_xpixel: u16,
    ws_ypixel: u16,
}

#[derive(Copy, Clone, Eq, PartialEq)]
enum FdKind {
    Empty,
    Stdin,
    Stdout,
    Stderr,
    File,
    Dir,
}

#[derive(Copy, Clone)]
struct FdEntry {
    kind: FdKind,
    flags: u64,
    offset: usize,
    path_len: usize,
    path: [u8; MAX_PATH],
}

impl FdEntry {
    const fn empty() -> Self {
        Self {
            kind: FdKind::Empty,
            flags: 0,
            offset: 0,
            path_len: 0,
            path: [0; MAX_PATH],
        }
    }
}

#[derive(Copy, Clone)]
struct TaskPosix {
    inited: bool,
    cwd_len: usize,
    cwd: [u8; MAX_PATH],
    brk_cur: u64,
    brk_min: u64,
    brk_max: u64,
    fds: [FdEntry; MAX_FDS],
}

impl TaskPosix {
    const fn new() -> Self {
        Self {
            inited: false,
            cwd_len: 1,
            cwd: {
                let mut b = [0u8; MAX_PATH];
                b[0] = b'/';
                b
            },
            brk_cur: 0,
            brk_min: 0,
            brk_max: 0,
            fds: [FdEntry::empty(); MAX_FDS],
        }
    }

    fn reset(&mut self) {
        self.inited = true;
        self.cwd_len = 1;
        self.cwd[0] = b'/';
        self.cwd[1] = 0;
        self.brk_cur = 0;
        self.brk_min = 0;
        self.brk_max = 0;
        for fd in self.fds.iter_mut() {
            *fd = FdEntry::empty();
        }
        self.fds[0].kind = FdKind::Stdin;
        self.fds[1].kind = FdKind::Stdout;
        self.fds[2].kind = FdKind::Stderr;
    }
}

struct PosixTable {
    tasks: [TaskPosix; MAX_TASKS],
    io_buf: [u8; FILE_IO_BUF],
}

static POSIX_LOCK: IrqSpinlock<PosixTable> = IrqSpinlock::new(PosixTable {
    tasks: [TaskPosix::new(); MAX_TASKS],
    io_buf: [0u8; FILE_IO_BUF],
});

#[no_mangle]
pub extern "C" fn posix_cleanup_task(tid: i32) {
    if tid >= 0 && (tid as usize) < MAX_TASKS {
        let mut tbl = POSIX_LOCK.lock();
        tbl.tasks[tid as usize].inited = false;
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

fn ensure_task_init(t: &mut TaskPosix) {
    if !t.inited {
        t.reset();
    }
    if t.brk_max == 0 {
        let mut base = 0u64;
        let mut size = 0u64;
        if unsafe { sched_current_user_bounds(&mut base, &mut size) } != 0 && size > 512 * 1024 {
            // Верхние 512 КБ (до 64 КБ стека) отводим под brk/mmap
            t.brk_min = base + size - 512 * 1024;
            t.brk_max = base + size - 64 * 1024;
            t.brk_cur = t.brk_min;
        }
    }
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

fn fill_stat_for_path(path: &str, st: &mut LinuxStat) -> i64 {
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
        st_blksize: 1024,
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

fn sys_posix_open(dirfd: i64, pathname_ptr: u64, flags: u64) -> i64 {
    let mut pbuf = [0u8; MAX_PATH];
    let Some(raw_path) = read_user_cstr(pathname_ptr, &mut pbuf) else {
        return -EFAULT;
    };

    let tid = current_tid();
    let mut resolved = [0u8; MAX_PATH];
    let rlen = {
        let mut tbl = POSIX_LOCK.lock();
        ensure_task_init(&mut tbl.tasks[tid]);
        if raw_path.starts_with('/') || dirfd == AT_FDCWD {
            let cwd = tbl.tasks[tid].cwd;
            let clen = tbl.tasks[tid].cwd_len;
            resolve_path_buf(&cwd[..clen], raw_path, &mut resolved)
        } else if dirfd >= 0 && (dirfd as usize) < MAX_FDS {
            let dfd = tbl.tasks[tid].fds[dirfd as usize];
            if dfd.kind != FdKind::Dir {
                return -ENOTDIR;
            }
            resolve_path_buf(&dfd.path[..dfd.path_len], raw_path, &mut resolved)
        } else {
            return -EBADF;
        }
    };

    let path = path_str(&resolved, rlen);
    let is_dir = ext4::ext4_is_dir(path);
    let exists = is_dir || ext4::ext4_find_inode_by_path(path).is_some();

    if (flags & O_DIRECTORY) != 0 && exists && !is_dir {
        return -ENOTDIR;
    }
    if is_dir && (flags & O_ACCMODE) != O_RDONLY {
        return -EISDIR;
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
    ensure_task_init(&mut tbl.tasks[tid]);

    let mut initial_off = 0usize;
    if !is_dir && (flags & O_APPEND) != 0 {
        let n = ext4::ext4_read_file_to_buffer(path, &mut tbl.io_buf);
        if n > 0 {
            initial_off = n as usize;
        }
    }

    let t = &mut tbl.tasks[tid];
    for fd in 3..MAX_FDS {
        if t.fds[fd].kind == FdKind::Empty {
            t.fds[fd].kind = if is_dir { FdKind::Dir } else { FdKind::File };
            t.fds[fd].flags = flags;
            t.fds[fd].offset = initial_off;
            t.fds[fd].path_len = rlen;
            t.fds[fd].path = resolved;
            return fd as i64;
        }
    }
    -EMFILE
}

fn sys_posix_read(fd: i64, buf_ptr: u64, count: u64) -> i64 {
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
    let entry = {
        let mut tbl = POSIX_LOCK.lock();
        ensure_task_init(&mut tbl.tasks[tid]);
        tbl.tasks[tid].fds[fd as usize]
    };

    match entry.kind {
        FdKind::Empty => -EBADF,
        FdKind::Stdout | FdKind::Stderr => -EBADF,
        FdKind::Stdin => {
            let mut n = 0usize;
            while n < dst.len() {
                let ch = unsafe { kbd_wait_char() };
                if ch <= 0 {
                    break;
                }
                let b = ch as u8;
                dst[n] = b;
                n += 1;
                if b == b'\n' || b == b'\r' {
                    dst[n - 1] = b'\n';
                    break;
                }
            }
            n as i64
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
            if entry.offset >= total_u {
                return 0;
            }
            let avail = total_u - entry.offset;
            let n = avail.min(dst.len());
            dst[..n].copy_from_slice(&tbl.io_buf[entry.offset..entry.offset + n]);
            tbl.tasks[tid].fds[fd as usize].offset += n;
            n as i64
        }
    }
}

fn sys_posix_write(fd: i64, buf_ptr: u64, count: u64) -> i64 {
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
        ensure_task_init(&mut tbl.tasks[tid]);
        tbl.tasks[tid].fds[fd as usize]
    };

    match entry.kind {
        FdKind::Empty | FdKind::Stdin | FdKind::Dir => -EBADF,
        FdKind::Stdout | FdKind::Stderr => sys_write(buf_ptr, count),
        FdKind::File => {
            if (entry.flags & O_ACCMODE) == O_RDONLY {
                return -EBADF;
            }
            let mut tbl = POSIX_LOCK.lock();
            let path = path_str(&entry.path, entry.path_len);
            let prev = ext4::ext4_read_file_to_buffer(path, &mut tbl.io_buf);
            let mut cur_len = if prev > 0 { prev as usize } else { 0 };
            let off = entry.offset;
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
            tbl.tasks[tid].fds[fd as usize].offset = off + src.len();
            src.len() as i64
        }
    }
}

fn dbg_putc(b: u8) {
    unsafe {
        core::arch::asm!("out dx, al", in("dx") 0x3F8u16, in("al") b, options(nomem, nostack));
    }
}
fn dbg_str(s: &str) {
    for &b in s.as_bytes() { dbg_putc(b); }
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
    dbg_str("[posix] sys="); dbg_hex(num); dbg_str(" a1="); dbg_hex(a1); dbg_str(" a2="); dbg_hex(a2); dbg_putc(b'\n');
    let ret: i64 = match num {
        // 0: read
        0 => sys_posix_read(a1 as i64, a2, a3),
        // 1: write
        1 => sys_posix_write(a1 as i64, a2, a3),
        // 2: open
        2 => sys_posix_open(AT_FDCWD, a1, a2),
        // 3: close
        3 => {
            let fd = a1 as i64;
            if fd < 0 || (fd as usize) >= MAX_FDS {
                return -EBADF;
            }
            let tid = current_tid();
            let mut tbl = POSIX_LOCK.lock();
            ensure_task_init(&mut tbl.tasks[tid]);
            if tbl.tasks[tid].fds[fd as usize].kind == FdKind::Empty {
                return -EBADF;
            }
            tbl.tasks[tid].fds[fd as usize] = FdEntry::empty();
            0
        }
        // 4: stat, 6: lstat
        4 | 6 => {
            let mut pbuf = [0u8; MAX_PATH];
            let Some(raw) = read_user_cstr(a1, &mut pbuf) else {
                return -EFAULT;
            };
            let tid = current_tid();
            let mut resolved = [0u8; MAX_PATH];
            let rlen = {
                let mut tbl = POSIX_LOCK.lock();
                ensure_task_init(&mut tbl.tasks[tid]);
                let cwd = tbl.tasks[tid].cwd;
                let clen = tbl.tasks[tid].cwd_len;
                resolve_path_buf(&cwd[..clen], raw, &mut resolved)
            };
            let mut st = unsafe { core::mem::zeroed::<LinuxStat>() };
            let r = fill_stat_for_path(path_str(&resolved, rlen), &mut st);
            if r < 0 {
                return r;
            }
            if !write_user(a2, &st) { -EFAULT } else { 0 }
        }
        // 5: fstat
        5 => {
            let fd = a1 as i64;
            if fd < 0 || (fd as usize) >= MAX_FDS {
                return -EBADF;
            }
            let tid = current_tid();
            let ent = {
                let mut tbl = POSIX_LOCK.lock();
                ensure_task_init(&mut tbl.tasks[tid]);
                tbl.tasks[tid].fds[fd as usize]
            };
            let mut st = unsafe { core::mem::zeroed::<LinuxStat>() };
            match ent.kind {
                FdKind::Empty => return -EBADF,
                FdKind::Stdin | FdKind::Stdout | FdKind::Stderr => {
                    st.st_mode = 0o020666; // char device
                    st.st_blksize = 1024;
                }
                FdKind::File | FdKind::Dir => {
                    let r = fill_stat_for_path(path_str(&ent.path, ent.path_len), &mut st);
                    if r < 0 {
                        return r;
                    }
                }
            }
            if !write_user(a2, &st) { -EFAULT } else { 0 }
        }
        // 8: lseek
        8 => {
            let fd = a1 as i64;
            let off = a2 as i64;
            let whence = a3 as i64;
            if fd < 0 || (fd as usize) >= MAX_FDS {
                return -EBADF;
            }
            let tid = current_tid();
            let mut tbl = POSIX_LOCK.lock();
            ensure_task_init(&mut tbl.tasks[tid]);
            let ent = tbl.tasks[tid].fds[fd as usize];
            if ent.kind != FdKind::File {
                return -EBADF;
            }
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
            if new_off < 0 {
                return -EINVAL;
            }
            tbl.tasks[tid].fds[fd as usize].offset = new_off as usize;
            new_off
        }
        // 9: mmap (MAP_ANONYMOUS из пула процесса)
        9 => {
            let len = (a2 + 4095) & !4095;
            if len == 0 {
                return -EINVAL;
            }
            let tid = current_tid();
            let mut tbl = POSIX_LOCK.lock();
            ensure_task_init(&mut tbl.tasks[tid]);
            let t = &mut tbl.tasks[tid];
            let aligned = (t.brk_cur + 4095) & !4095;
            if aligned.saturating_add(len) > t.brk_max {
                return -12; // ENOMEM
            }
            t.brk_cur = aligned + len;
            unsafe {
                core::ptr::write_bytes(aligned as *mut u8, 0, len as usize);
            }
            aligned as i64
        }
        // 10: mprotect, 11: munmap, 13: rt_sigaction, 14: rt_sigprocmask
        10 | 11 | 13 | 14 => 0,
        // 12: brk
        12 => {
            let tid = current_tid();
            let mut tbl = POSIX_LOCK.lock();
            ensure_task_init(&mut tbl.tasks[tid]);
            let t = &mut tbl.tasks[tid];
            if a1 >= t.brk_min && a1 <= t.brk_max {
                if a1 > t.brk_cur {
                    unsafe {
                        core::ptr::write_bytes(t.brk_cur as *mut u8, 0, (a1 - t.brk_cur) as usize);
                    }
                }
                t.brk_cur = a1;
            }
            t.brk_cur as i64
        }
        // 16: ioctl
        16 => {
            let fd = a1 as i64;
            if fd < 0 || fd > 2 {
                return -ENOTTY;
            }
            match a2 {
                TCGETS => 0,
                TIOCGWINSZ => {
                    let ws = WinSize {
                        ws_row: 40,
                        ws_col: 120,
                        ws_xpixel: 1920,
                        ws_ypixel: 1080,
                    };
                    if write_user(a3, &ws) { 0 } else { -EFAULT }
                }
                _ => -ENOTTY,
            }
        }
        // 19: readv
        19 => {
            let mut total = 0i64;
            for i in 0..a3 {
                let Some(iov) = read_user::<IoVec>(a2 + i * size_of::<IoVec>() as u64) else {
                    return -EFAULT;
                };
                if iov.iov_len == 0 {
                    continue;
                }
                let r = sys_posix_read(a1 as i64, iov.iov_base, iov.iov_len);
                if r < 0 {
                    return if total > 0 { total } else { r };
                }
                total += r;
                if (r as u64) < iov.iov_len {
                    break;
                }
            }
            total
        }
        // 20: writev
        20 => {
            let mut total = 0i64;
            for i in 0..a3 {
                let Some(iov) = read_user::<IoVec>(a2 + i * size_of::<IoVec>() as u64) else {
                    return -EFAULT;
                };
                if iov.iov_len == 0 {
                    continue;
                }
                let w = sys_posix_write(a1 as i64, iov.iov_base, iov.iov_len);
                if w < 0 {
                    return if total > 0 { total } else { w };
                }
                total += w;
            }
            total
        }
        // 21: access
        21 => {
            let mut pbuf = [0u8; MAX_PATH];
            let Some(raw) = read_user_cstr(a1, &mut pbuf) else {
                return -EFAULT;
            };
            let tid = current_tid();
            let mut resolved = [0u8; MAX_PATH];
            let rlen = {
                let mut tbl = POSIX_LOCK.lock();
                ensure_task_init(&mut tbl.tasks[tid]);
                let cwd = tbl.tasks[tid].cwd;
                let clen = tbl.tasks[tid].cwd_len;
                resolve_path_buf(&cwd[..clen], raw, &mut resolved)
            };
            let path = path_str(&resolved, rlen);
            if ext4::ext4_is_dir(path) || ext4::ext4_find_inode_by_path(path).is_some() {
                0
            } else {
                -ENOENT
            }
        }
        // 24: sched_yield
        24 => {
            unsafe { sched_yield() };
            0
        }
        // 32: dup
        32 => {
            let oldfd = a1 as i64;
            if oldfd < 0 || (oldfd as usize) >= MAX_FDS {
                return -EBADF;
            }
            let tid = current_tid();
            let mut tbl = POSIX_LOCK.lock();
            ensure_task_init(&mut tbl.tasks[tid]);
            let ent = tbl.tasks[tid].fds[oldfd as usize];
            if ent.kind == FdKind::Empty {
                return -EBADF;
            }
            for nfd in 0..MAX_FDS {
                if tbl.tasks[tid].fds[nfd].kind == FdKind::Empty {
                    tbl.tasks[tid].fds[nfd] = ent;
                    return nfd as i64;
                }
            }
            -EMFILE
        }
        // 33: dup2
        33 => {
            let oldfd = a1 as i64;
            let newfd = a2 as i64;
            if oldfd < 0 || newfd < 0 || (oldfd as usize) >= MAX_FDS || (newfd as usize) >= MAX_FDS {
                return -EBADF;
            }
            let tid = current_tid();
            let mut tbl = POSIX_LOCK.lock();
            ensure_task_init(&mut tbl.tasks[tid]);
            let ent = tbl.tasks[tid].fds[oldfd as usize];
            if ent.kind == FdKind::Empty {
                return -EBADF;
            }
            tbl.tasks[tid].fds[newfd as usize] = ent;
            newfd
        }
        // 35: nanosleep
        35 => {
            let Some(ts) = read_user::<Timespec>(a1) else {
                return -EFAULT;
            };
            let ms = (ts.tv_sec.max(0) as u64) * 1000 + (ts.tv_nsec.max(0) as u64) / 1_000_000;
            let ticks_wait = (ms + 9) / 10;
            let start = unsafe { sched_get_total_ticks() };
            while unsafe { sched_get_total_ticks() }.saturating_sub(start) < ticks_wait {
                unsafe { sched_yield() };
            }
            0
        }
        // 39: getpid, 186: gettid
        39 | 186 => current_tid() as i64,
        // 60: exit, 231: exit_group
        60 | 231 => {
            unsafe { sched_exit_current(a1) };
            0
        }
        // 63: uname
        63 => {
            // struct new_utsname: 6 полей по 65 байт = 390 байт
            let Some(out) = user_slice_mut(a1, 390) else {
                return -EFAULT;
            };
            for b in out.iter_mut() {
                *b = 0;
            }
            let fields: [&[u8]; 5] = [
                b"Linux",
                b"pillarix",
                b"6.0.0-pillarix",
                b"#1 SMP Pillarix OS",
                b"x86_64",
            ];
            for (idx, val) in fields.iter().enumerate() {
                let off = idx * 65;
                let n = val.len().min(64);
                out[off..off + n].copy_from_slice(&val[..n]);
            }
            0
        }
        // 72: fcntl
        72 => {
            let fd = a1 as i64;
            if fd < 0 || (fd as usize) >= MAX_FDS {
                return -EBADF;
            }
            match a2 {
                1 | 2 => 0, // F_GETFD / F_SETFD
                3 => {
                    let tid = current_tid();
                    let mut tbl = POSIX_LOCK.lock();
                    ensure_task_init(&mut tbl.tasks[tid]);
                    tbl.tasks[tid].fds[fd as usize].flags as i64
                }
                _ => 0,
            }
        }
        // 79: getcwd
        79 => {
            let tid = current_tid();
            let (cwd, clen) = {
                let mut tbl = POSIX_LOCK.lock();
                ensure_task_init(&mut tbl.tasks[tid]);
                (tbl.tasks[tid].cwd, tbl.tasks[tid].cwd_len)
            };
            if a2 < (clen as u64 + 1) {
                return -34; // ERANGE
            }
            let Some(dst) = user_slice_mut(a1, clen as u64 + 1) else {
                return -EFAULT;
            };
            dst[..clen].copy_from_slice(&cwd[..clen]);
            dst[clen] = 0;
            a1 as i64
        }
        // 80: chdir
        80 => {
            let mut pbuf = [0u8; MAX_PATH];
            let Some(raw) = read_user_cstr(a1, &mut pbuf) else {
                return -EFAULT;
            };
            let tid = current_tid();
            let mut resolved = [0u8; MAX_PATH];
            let rlen = {
                let mut tbl = POSIX_LOCK.lock();
                ensure_task_init(&mut tbl.tasks[tid]);
                let cwd = tbl.tasks[tid].cwd;
                let clen = tbl.tasks[tid].cwd_len;
                resolve_path_buf(&cwd[..clen], raw, &mut resolved)
            };
            if !ext4::ext4_is_dir(path_str(&resolved, rlen)) {
                return -ENOENT;
            }
            let mut tbl = POSIX_LOCK.lock();
            tbl.tasks[tid].cwd = resolved;
            tbl.tasks[tid].cwd_len = rlen;
            0
        }
        // 83: mkdir
        83 => {
            let mut pbuf = [0u8; MAX_PATH];
            let Some(raw) = read_user_cstr(a1, &mut pbuf) else {
                return -EFAULT;
            };
            let tid = current_tid();
            let mut resolved = [0u8; MAX_PATH];
            let rlen = {
                let mut tbl = POSIX_LOCK.lock();
                ensure_task_init(&mut tbl.tasks[tid]);
                let cwd = tbl.tasks[tid].cwd;
                let clen = tbl.tasks[tid].cwd_len;
                resolve_path_buf(&cwd[..clen], raw, &mut resolved)
            };
            let path = path_str(&resolved, rlen);
            if ext4::ext4_is_dir(path) {
                return -EEXIST;
            }
            let (dir, name) = ext4::ext4_split_path(path);
            if ext4::ext4_create_dir(dir, name) == 0 { 0 } else { -EACCES }
        }
        // 84: rmdir, 87: unlink
        84 | 87 => {
            let mut pbuf = [0u8; MAX_PATH];
            let Some(raw) = read_user_cstr(a1, &mut pbuf) else {
                return -EFAULT;
            };
            let tid = current_tid();
            let mut resolved = [0u8; MAX_PATH];
            let rlen = {
                let mut tbl = POSIX_LOCK.lock();
                ensure_task_init(&mut tbl.tasks[tid]);
                let cwd = tbl.tasks[tid].cwd;
                let clen = tbl.tasks[tid].cwd_len;
                resolve_path_buf(&cwd[..clen], raw, &mut resolved)
            };
            let r = ext4::ext4_remove(path_str(&resolved, rlen));
            if r == 0 { 0 } else if r == -21 { -ENOTEMPTY } else { -ENOENT }
        }
        // 102..110: uid/gid/ppid
        102 | 104 | 107 | 108 | 110 => 0,
        // 158: arch_prctl
        158 => match a1 {
            ARCH_SET_FS => {
                unsafe { sched_set_current_fs_base(a2) };
                0
            }
            ARCH_GET_FS => {
                let val = unsafe { sched_get_current_fs_base() };
                if write_user(a2, &val) { 0 } else { -EFAULT }
            }
            _ => -EINVAL,
        },
        // 201: time
        201 => {
            let secs = (unsafe { sched_get_total_ticks() } / 100) as i64;
            if a1 != 0 {
                let _ = write_user(a1, &secs);
            }
            secs
        }
        // 217: getdents64
        217 => {
            let fd = a1 as i64;
            if fd < 0 || (fd as usize) >= MAX_FDS {
                return -EBADF;
            }
            let Some(out) = user_slice_mut(a2, a3) else {
                return -EFAULT;
            };
            let tid = current_tid();
            let ent = {
                let mut tbl = POSIX_LOCK.lock();
                ensure_task_init(&mut tbl.tasks[tid]);
                tbl.tasks[tid].fds[fd as usize]
            };
            if ent.kind != FdKind::Dir {
                return -ENOTDIR;
            }
            let mut items = [Ext4DirItem {
                name: [0; 256],
                file_type: 0,
            }; 64];
            let cnt = ext4::ext4_list_dir(path_str(&ent.path, ent.path_len), &mut items);
            if cnt <= 0 || ent.offset >= cnt as usize {
                return 0;
            }
            let mut pos = 0usize;
            let mut idx = ent.offset;
            while idx < cnt as usize {
                let nlen = items[idx].name.iter().position(|&b| b == 0).unwrap_or(0);
                let reclen = (19 + nlen + 1 + 7) & !7;
                if pos + reclen > out.len() {
                    break;
                }
                let ino = (idx + 1) as u64;
                let d_off = (idx + 1) as i64;
                let d_type = if items[idx].file_type == 2 { 4u8 } else { 8u8 };
                out[pos..pos + 8].copy_from_slice(&ino.to_le_bytes());
                out[pos + 8..pos + 16].copy_from_slice(&d_off.to_le_bytes());
                out[pos + 16..pos + 18].copy_from_slice(&(reclen as u16).to_le_bytes());
                out[pos + 18] = d_type;
                out[pos + 19..pos + 19 + nlen].copy_from_slice(&items[idx].name[..nlen]);
                for z in (pos + 19 + nlen)..(pos + reclen) {
                    out[z] = 0;
                }
                pos += reclen;
                idx += 1;
            }
            let mut tbl = POSIX_LOCK.lock();
            tbl.tasks[tid].fds[fd as usize].offset = idx;
            pos as i64
        }
        // 218: set_tid_address
        218 => current_tid() as i64,
        // 228: clock_gettime
        228 => {
            let ticks = unsafe { sched_get_total_ticks() };
            let ts = Timespec {
                tv_sec: (ticks / 100) as i64,
                tv_nsec: ((ticks % 100) * 10_000_000) as i64,
            };
            if write_user(a2, &ts) { 0 } else { -EFAULT }
        }
        // 257: openat
        257 => sys_posix_open(a1 as i64, a2, a3),
        // 262: newfstatat
        262 => {
            let mut pbuf = [0u8; MAX_PATH];
            let Some(raw) = read_user_cstr(a2, &mut pbuf) else {
                return -EFAULT;
            };
            let tid = current_tid();
            let mut resolved = [0u8; MAX_PATH];
            let rlen = {
                let mut tbl = POSIX_LOCK.lock();
                ensure_task_init(&mut tbl.tasks[tid]);
                if raw.starts_with('/') || (a1 as i64) == AT_FDCWD {
                    let cwd = tbl.tasks[tid].cwd;
                    let clen = tbl.tasks[tid].cwd_len;
                    resolve_path_buf(&cwd[..clen], raw, &mut resolved)
                } else {
                    return -EBADF;
                }
            };
            let mut st = unsafe { core::mem::zeroed::<LinuxStat>() };
            let r = fill_stat_for_path(path_str(&resolved, rlen), &mut st);
            if r < 0 { return r; }
            if !write_user(a3, &st) { -EFAULT } else { 0 }
        }
        // 263: unlinkat
        263 => {
            let mut pbuf = [0u8; MAX_PATH];
            let Some(raw) = read_user_cstr(a2, &mut pbuf) else {
                return -EFAULT;
            };
            let tid = current_tid();
            let mut resolved = [0u8; MAX_PATH];
            let rlen = {
                let mut tbl = POSIX_LOCK.lock();
                ensure_task_init(&mut tbl.tasks[tid]);
                let cwd = tbl.tasks[tid].cwd;
                let clen = tbl.tasks[tid].cwd_len;
                resolve_path_buf(&cwd[..clen], raw, &mut resolved)
            };
            let r = ext4::ext4_remove(path_str(&resolved, rlen));
            if r == 0 { 0 } else if r == -21 { -ENOTEMPTY } else { -ENOENT }
        }
        // 269: faccessat
        269 => {
            let mut pbuf = [0u8; MAX_PATH];
            let Some(raw) = read_user_cstr(a2, &mut pbuf) else {
                return -EFAULT;
            };
            let tid = current_tid();
            let mut resolved = [0u8; MAX_PATH];
            let rlen = {
                let mut tbl = POSIX_LOCK.lock();
                ensure_task_init(&mut tbl.tasks[tid]);
                let cwd = tbl.tasks[tid].cwd;
                let clen = tbl.tasks[tid].cwd_len;
                resolve_path_buf(&cwd[..clen], raw, &mut resolved)
            };
            let path = path_str(&resolved, rlen);
            if ext4::ext4_is_dir(path) || ext4::ext4_find_inode_by_path(path).is_some() {
                0
            } else {
                -ENOENT
            }
        }
        // 302: prlimit64
        302 => {
            if a4 != 0 {
                let rlim = [2 * 1024 * 1024u64, 2 * 1024 * 1024u64];
                if !write_user(a4, &rlim) {
                    return -EFAULT;
                }
            }
            0
        }
        // 318: getrandom
        318 => {
            let Some(out) = user_slice_mut(a1, a2) else {
                return -EFAULT;
            };
            let mut seed = unsafe { sched_get_total_ticks() } ^ 0x9E37_79B9_7F4A_7C15;
            for b in out.iter_mut() {
                seed ^= seed << 13;
                seed ^= seed >> 7;
                seed ^= seed << 17;
                *b = (seed & 0xFF) as u8;
            }
            out.len() as i64
        }
        _ => {
            let _ = (a4, EPERM);
            -ENOSYS
        }
    };
    dbg_str("[posix] ret="); dbg_hex(ret as u64); dbg_putc(b'\n');
    ret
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
