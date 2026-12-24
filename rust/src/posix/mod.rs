mod arena;
mod constants;
mod fs;
mod ipc;
mod mm;
mod net;
mod types;
mod uaccess;

use core::mem::size_of;
use crate::ext4;
use crate::ffi::{
    g_screen_h, g_screen_w, px_spawn, px_wait, sched_block_current,
    sched_block_current_until, sched_clone_user_thread,
    sched_current_heap_bounds, sched_current_tgid, sched_current_tid,
    sched_current_user_bounds, sched_exit_current, sched_exit_group,
    sched_fork_user_process, sched_get_current_fs_base, sched_get_total_ticks,
    sched_prepare_block_current, sched_set_current_fs_base, sched_yield,
    smp_cpu_count, vm_map_user,
};
use arena::{
    ARENA_MAX_SLOTS, EXT4_IO, futex_cleanup_tid, futex_register_waiter,
    futex_resolve_key, fill_random_bytes, futex_requeue_key, futex_unregister_waiter,
    futex_wake_key, set_poll_waiter,
};
use constants::*;
use fs::*;
use ipc::*;
use mm::*;
use net::*;
use types::*;
use uaccess::*;

pub(crate) fn current_uid() -> u32 {
    let tid = current_tid();
    if let Some(tlock) = TASKS.get_existing(tid) {
        let t = tlock.lock();
        if t.inited {
            return t.euid;
        }
    }
    0
}

pub(crate) fn current_gid() -> u32 {
    let tid = current_tid();
    if let Some(tlock) = TASKS.get_existing(tid) {
        let t = tlock.lock();
        if t.inited {
            return t.egid;
        }
    }
    0
}

pub(crate) fn current_is_root() -> bool {
    let tid = current_tid();
    if let Some(tlock) = TASKS.get_existing(tid) {
        let t = tlock.lock();
        if !t.inited {
            return tid == 0;
        }
        return t.euid == 0;
    }
    tid == 0
}

#[unsafe(no_mangle)]
pub extern "C" fn posix_set_task_creds(tid: i32, uid: u32, gid: u32, parent_tid: i32) {
    if tid < 0 || (tid as usize) >= ARENA_MAX_SLOTS {
        return;
    }
    if let Some(clock) = TASKS.get_or_alloc(tid as usize) {
        let mut c = clock.lock();
        if !c.inited {
            c.reset(tid as usize);
        }
        c.uid = uid;
        c.gid = gid;
        c.euid = uid;
        c.egid = gid;
        if parent_tid >= 0 {
            c.ppid = parent_tid;
        }
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn posix_inherit_creds(parent_tid: i32, child_tid: i32) {
    if child_tid < 0 || (child_tid as usize) >= ARENA_MAX_SLOTS {
        return;
    }
    let mut uid = 0u32;
    let mut gid = 0u32;
    let mut euid = 0u32;
    let mut egid = 0u32;
    if parent_tid >= 0 && (parent_tid as usize) < ARENA_MAX_SLOTS {
        if let Some(plock) = TASKS.get_existing(parent_tid as usize) {
            let p = plock.lock();
            uid = p.uid;
            gid = p.gid;
            euid = p.euid;
            egid = p.egid;
        }
    }
    if let Some(clock) = TASKS.get_or_alloc(child_tid as usize) {
        let mut c = clock.lock();
        if !c.inited {
            c.reset(child_tid as usize);
        }
        c.uid = uid;
        c.gid = gid;
        c.euid = euid;
        c.egid = egid;
        if parent_tid >= 0 {
            c.ppid = parent_tid;
        }
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn posix_cleanup_task(tid: i32) {
    if tid < 0 || (tid as usize) >= ARENA_MAX_SLOTS {
        return;
    }
    let idx = tid as usize;
    futex_cleanup_tid(idx);
    set_poll_waiter(idx, false);

    let Some(tlock) = TASKS.get_existing(idx) else { return; };
    let mut to_release = arena::DynVec::<FdEntry>::new();
    let is_leader;
    {
        let mut t = tlock.lock();
        is_leader = !t.inited || t.tgid == idx;
        if is_leader {
            let n = t.fd_len();
            for fd in 0..n {
                if let Some(ent) = t.fd_get(fd) {
                    if ent.kind != FdKind::Empty {
                        let _ = to_release.push(ent);
                        if let Some(slot) = t.fd_get_mut(fd) {
                            *slot = FdEntry::empty();
                        }
                    }
                }
            }
        }
        t.inited = false;
        t.vm_regions.free_mem();
        t.fds.free_mem();
    }
    crate::svc::svc_cleanup_tid(tid);
    if is_leader {
        for &ent in to_release.as_slice() {
            release_fd_entry(ent);
        }
        crate::syscall::shm_cleanup_tgid(tid);
    }
    to_release.free_mem();
}

pub(in crate::posix) fn current_tid() -> usize {
    let tid = unsafe { sched_current_tid() };
    if tid >= 0 && (tid as usize) < ARENA_MAX_SLOTS {
        tid as usize
    } else {
        0
    }
}

pub(in crate::posix) fn current_tgid() -> usize {
    let tgid = unsafe { sched_current_tgid() };
    if tgid >= 0 && (tgid as usize) < ARENA_MAX_SLOTS {
        tgid as usize
    } else {
        current_tid()
    }
}

pub(in crate::posix) fn ensure_task_init(t: &mut TaskPosix, tid: usize) {
    if !t.inited {
        t.reset(tid);
    }
    if t.brk_max == 0 {
        let mut hstart = 0u64;
        let mut hend = 0u64;
        if unsafe { sched_current_heap_bounds(&mut hstart, &mut hend) } != 0 && hend > hstart {
            let span = hend - hstart;
            let brk_cap = (span / 2).min(16 * 1024 * 1024);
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

#[unsafe(no_mangle)]
pub extern "C" fn posix_syscall_dispatch(
    num: u64,
    a1: u64,
    a2: u64,
    a3: u64,
    a4: u64,
    a5: u64,
    a6: u64,
) -> i64 {
    let ret = posix_syscall_dispatch_inner(num, a1, a2, a3, a4, a5, a6);
    if (ret == -EFAULT || ret == -EPERM || ret == -EACCES || ret == -ENOSYS)
        && !matches!(num, 204 | 274 | 324 | 332 | 334)
    {
        dbg_str("[posix] err sys=");
        dbg_hex(num);
        dbg_str(" ret=");
        dbg_hex((-ret) as u64);
        dbg_putc(b'\n');
    }
    ret
}

fn posix_syscall_dispatch_inner(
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
            if fd < 0 {
                return -EBADF;
            }
            let tid = current_tid();
            if let Some(tlock) = TASKS.get_or_alloc(tid) {
                let mut t = tlock.lock();
                ensure_task_init(&mut t, tid);
            }
            close_fd_in_task(tid, fd as usize)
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
            if fd < 0 { return -EBADF; }
            let tid = current_tid();
            let ent = {
                let Some(tlock) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
                let mut t = tlock.lock();
                ensure_task_init(&mut t, tid);
                t.fd_get(fd as usize).unwrap_or(FdEntry::empty())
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
                FdKind::UnixSock => {
                    st.st_mode = 0o140600;
                    st.st_blksize = 4096;
                }
                FdKind::MemFd => {
                    let Some(mlock) = MEMFDS.get_existing(ent.aux_id) else { return -EBADF; };
                    st.st_mode = 0o100600;
                    st.st_size = mlock.lock().size as i64;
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
            if fd < 0 { return -EBADF; }
            let tid = current_tid();
            let ent = {
                let Some(tlock) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
                let mut t = tlock.lock();
                ensure_task_init(&mut t, tid);
                t.fd_get(fd as usize).unwrap_or(FdEntry::empty())
            };
            if ent.kind != FdKind::File && ent.kind != FdKind::MemFd { return -EBADF; }
            let size = if ent.kind == FdKind::MemFd {
                let Some(mlock) = MEMFDS.get_existing(ent.aux_id) else { return -EBADF; };
                mlock.lock().size as i64
            } else {
                let mut io = EXT4_IO.lock();
                let Some(buf) = io.ensure_buf(FILE_IO_BUF) else { return -ENOMEM; };
                let path = path_str(&ent.path, ent.path_len);
                let n = ext4::ext4_read_file_to_buffer(path, buf);
                if n < 0 { 0i64 } else { n as i64 }
            };
            let new_off = match whence {
                SEEK_SET => off,
                SEEK_CUR => (ent.offset as i64).saturating_add(off),
                SEEK_END => size.saturating_add(off),
                _ => return -EINVAL,
            };
            if new_off < 0 { return -EINVAL; }
            if let Some(tlock) = TASKS.get_existing(tid) {
                if let Some(slot) = tlock.lock().fd_get_mut(fd as usize) {
                    slot.offset = new_off as usize;
                }
            }
            new_off
        }
        9 => {                                                                         // mmap
            let Some(len) = a2.checked_next_multiple_of(4096) else { return -EINVAL; };
            if len == 0 { return -EINVAL; }
            let shared = (a4 & MAP_SHARED) != 0;
            let fixed = (a4 & MAP_FIXED) != 0;
            let anon = (a4 & MAP_ANONYMOUS) != 0;
            let fd = a5 as i32 as i64;
            let file_off = a6 as usize;
            let leader = current_tgid();

            let fd_ent = {
                let Some(tlock) = TASKS.get_or_alloc(leader) else { return -ENOMEM; };
                let mut t = tlock.lock();
                ensure_task_init(&mut t, leader);
                if !anon && fd >= 0 { t.fd_get(fd as usize) } else { None }
            };

            if !anon && shared {
                if let Some(ent) = fd_ent {
                    if ent.kind == FdKind::MemFd {
                        let Some(mlock) = MEMFDS.get_existing(ent.aux_id) else { return -EINVAL; };
                        let m = *mlock.lock();
                        if !m.used || m.aligned_ptr == 0 || file_off.checked_add(len as usize).map_or(true, |end| end > m.cap) {
                            return -EINVAL;
                        }
                        let map_addr = (m.aligned_ptr + file_off) as *mut u8;
                        if unsafe { vm_map_user(map_addr, len, 0) } != 0 {
                            return -ENOMEM;
                        }
                        return map_addr as u64 as i64;
                    }
                }
            }

            let addr = {
                let Some(tlock) = TASKS.get_or_alloc(leader) else { return -ENOMEM; };
                let mut t = tlock.lock();
                match vm_alloc_region(&mut t, a1, len, fixed, (a3 & 4) != 0) {
                    Ok(a) => a,
                    Err(e) => return e,
                }
            };

            if !anon {
                if let Some(ent) = fd_ent {
                    if ent.kind == FdKind::File {
                        let mut io = EXT4_IO.lock();
                        if let Some(buf) = io.ensure_buf(FILE_IO_BUF) {
                            let path = path_str(&ent.path, ent.path_len);
                            let total = ext4::ext4_read_file_to_buffer(path, buf);
                            if total > 0 && file_off < (total as usize) {
                                let avail = (total as usize) - file_off;
                                let copy_n = avail.min(a2 as usize).min(len as usize);
                                if unsafe { crate::ffi::user_ptr_ok_write(addr, copy_n as u64) } != 0 {
                                    let _smap = SmapGuard::new();
                                    unsafe {
                                        let dst = core::slice::from_raw_parts_mut(addr as *mut u8, copy_n);
                                        dst.copy_from_slice(&buf[file_off..file_off + copy_n]);
                                    }
                                }
                            }
                        }
                    } else if ent.kind == FdKind::MemFd {
                        if let Some(mlock) = MEMFDS.get_existing(ent.aux_id) {
                            let m = *mlock.lock();
                            if m.used && m.aligned_ptr != 0 && file_off < m.size {
                                let avail = m.size - file_off;
                                let copy_n = avail.min(a2 as usize).min(len as usize);
                                if unsafe { crate::ffi::user_ptr_ok_write(addr, copy_n as u64) } != 0 {
                                    let _smap = SmapGuard::new();
                                    unsafe {
                                        let src = core::slice::from_raw_parts((m.aligned_ptr + file_off) as *const u8, copy_n);
                                        let dst = core::slice::from_raw_parts_mut(addr as *mut u8, copy_n);
                                        dst.copy_from_slice(src);
                                    }
                                }
                            }
                        }
                    }
                }
            }
            if a3 != 7 {
                let _ = unsafe { crate::ffi::vm_protect_user(addr, len, a3) };
            }
            addr as i64
        }
        11 => {                                                                        // munmap
            let leader = current_tgid();
            let r = {
                let Some(tlock) = TASKS.get_or_alloc(leader) else { return -ENOMEM; };
                let mut t = tlock.lock();
                ensure_task_init(&mut t, leader);
                vm_free_region(&mut t, a1, a2)
            };
            if r < 0 {
                let n = MEMFDS.allocated_len();
                for i in 0..n {
                    if let Some(ml) = MEMFDS.get_existing(i) {
                        let m = ml.lock();
                        if m.used && m.aligned_ptr != 0 {
                            let base = m.aligned_ptr as u64;
                            if a1 >= base && a1 < base + (m.cap as u64) {
                                return 0;
                            }
                        }
                    }
                }
            }
            r
        }
        10 => {                                                                        // mprotect
            if a2 == 0 { return 0; }
            if a1 == 0 || (a1 & 4095) != 0 { return -EINVAL; }
            if unsafe { crate::ffi::vm_protect_user(a1, a2, a3) } == 0 { 0 } else { -ENOMEM }
        }
        26 | 27 => -ENOSYS,                                                            // msync, mincore
        28 => 0,                                                                       // madvise
        12 => {                                                                        // brk
            let tid = current_tid();
            let Some(tlock) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
            let mut t = tlock.lock();
            ensure_task_init(&mut t, tid);
            if a1 >= t.brk_min && a1 <= t.brk_max {
                if a1 > t.brk_cur {
                    let map_start = t.brk_cur & !4095;
                    let Some(map_end) = a1.checked_next_multiple_of(4096) else { return t.brk_cur as i64; };
                    if map_end > map_start {
                        let _ = unsafe { vm_map_user(map_start as *mut u8, map_end - map_start, 0) };
                    }
                    {
                        let _smap = SmapGuard::new();
                        unsafe { core::ptr::write_bytes(t.brk_cur as *mut u8, 0, (a1 - t.brk_cur) as usize); }
                    }
                }
                t.brk_cur = a1;
            }
            t.brk_cur as i64
        }
        13 => {                                                                        // rt_sigaction
            let sig = a1 as usize;
            if sig == 0 || sig >= MAX_SIGNALS || sig == 9 || sig == 19 { return -EINVAL; }
            let tid = current_tid();
            let Some(tlock) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
            let mut t = tlock.lock();
            ensure_task_init(&mut t, tid);
            if a3 != 0 && !write_user(a3, &t.sig_actions[sig]) { return -EFAULT; }
            if a2 != 0 {
                let Some(act) = read_user::<SigAction>(a2) else { return -EFAULT; };
                t.sig_actions[sig] = act;
            }
            0
        }
        14 => {                                                                        // rt_sigprocmask
            let tid = current_tid();
            let Some(tlock) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
            let mut t = tlock.lock();
            ensure_task_init(&mut t, tid);
            if a3 != 0 && !write_user(a3, &t.sig_mask) { return -EFAULT; }
            if a2 != 0 {
                let Some(set) = read_user::<u64>(a2) else { return -EFAULT; };
                match a1 {
                    0 => t.sig_mask |= set,
                    1 => t.sig_mask &= !set,
                    2 => t.sig_mask = set,
                    _ => return -EINVAL,
                }
            }
            0
        }
        15 => -ENOSYS,                                                                 // rt_sigreturn
        16 => {                                                                        // Команды ioctl
            let fd = a1 as i64;
            if fd < 0 { return -EBADF; }
            let tid = current_tid();
            let ent = {
                let Some(tlock) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
                let mut t = tlock.lock();
                ensure_task_init(&mut t, tid);
                t.fd_get(fd as usize).unwrap_or(FdEntry::empty())
            };
            match ent.kind {
                FdKind::PtyMaster | FdKind::PtySlave => {
                    let pid = ent.aux_id;
                    let Some(plock) = PTYS.get_existing(pid) else { return -EBADF; };
                    let mut p = plock.lock();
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
                            if !copy_bytes_to_user(a3, &td[..36]) { return -EFAULT; }
                            0
                        }
                        TCSETS | TCSETSW | TCSETSF => {
                            let mut tbuf = [0u8; 36];
                            if !crate::uaccess::copy_bytes_from_user(a3, &mut tbuf) { return -EFAULT; }
                            p.termios[..36].copy_from_slice(&tbuf);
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
                            let Some(tlock) = TASKS.get_existing(tid) else { return -EBADF; };
                            tlock.lock().termios
                        };
                        if !copy_bytes_to_user(a3, &tdata[..36]) { return -EFAULT; }
                        0
                    }
                    TCSETS | TCSETSW | TCSETSF => {
                        let mut tbuf = [0u8; 36];
                        if !crate::uaccess::copy_bytes_from_user(a3, &mut tbuf) { return -EFAULT; }
                        let Some(tlock) = TASKS.get_existing(tid) else { return -EBADF; };
                        tlock.lock().termios[..36].copy_from_slice(&tbuf);
                        0
                    }
                    TIOCGWINSZ => {
                        let ws = if crate::syscall::tty_capture_active() {
                            WinSize { ws_row: 36, ws_col: 120, ws_xpixel: 1200, ws_ypixel: 720 }
                        } else {
                            let (sw, sh) = unsafe { (g_screen_w, g_screen_h) };
                            WinSize { ws_row: (sh / 20) as u16, ws_col: (sw / 10) as u16, ws_xpixel: sw as u16, ws_ypixel: sh as u16 }
                        };
                        if write_user(a3, &ws) { 0 } else { -EFAULT }
                    }
                    TIOCGPGRP => {
                        let pg = TASKS.get_existing(tid).map(|l| l.lock().pgid).unwrap_or(1);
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
        23 => {                                                                        // select (basic)
            let nfds = a1 as usize;
            if nfds > 64 { return -EINVAL; }
            let mut ready = 0i64;
            let rmask = if a2 != 0 { read_user::<u64>(a2).unwrap_or(0) } else { 0 };
            let wmask = if a3 != 0 { read_user::<u64>(a3).unwrap_or(0) } else { 0 };
            let mut out_r = 0u64;
            let mut out_w = 0u64;
            let tid = current_tid();
            let mut ents = [(FdKind::Empty, 0usize); 64];
            {
                let Some(tlock) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
                let mut t = tlock.lock();
                ensure_task_init(&mut t, tid);
                for fd in 0..nfds {
                    if let Some(e) = t.fd_get(fd) {
                        ents[fd] = (e.kind, e.aux_id);
                    }
                }
            }
            for fd in 0..nfds {
                let bit = 1u64 << fd;
                let (ekind, eaux) = ents[fd];
                if (rmask & bit) != 0 {
                    let ok = match ekind {
                        FdKind::File | FdKind::DevZero | FdKind::DevUrandom => true,
                        FdKind::PipeRead => PIPES.get_existing(eaux).map(|l| {
                            let p = l.lock();
                            p.len > 0 || p.writers == 0
                        }).unwrap_or(false),
                        FdKind::PtyMaster => PTYS.get_existing(eaux).map(|l| l.lock().s2m_len > 0).unwrap_or(false),
                        FdKind::PtySlave => PTYS.get_existing(eaux).map(|l| l.lock().m2s_len > 0).unwrap_or(false),
                        FdKind::UnixSock => UNIX_SOCKS.get_existing(eaux).map(|l| {
                            let sk = l.lock();
                            match sk.state {
                                UnixSockState::Listening => sk.accept_len > 0,
                                UnixSockState::Connected => sk.rx_len > 0 || sk.passed_len > 0 || sk.peer_closed,
                                _ => false,
                            }
                        }).unwrap_or(false),
                        _ => false,
                    };
                    if ok { out_r |= bit; ready += 1; }
                }
                if (wmask & bit) != 0 && ekind != FdKind::Empty {
                    out_w |= bit;
                    ready += 1;
                }
            }
            if a2 != 0 { let _ = write_user(a2, &out_r); }
            if a3 != 0 { let _ = write_user(a3, &out_w); }
            ready
        }
        24 => { unsafe { sched_yield() }; 0 }                                          // sched_yield
        25 => {                                                                        // mremap
            let leader = current_tgid();
            let Some(tlock) = TASKS.get_or_alloc(leader) else { return -ENOMEM; };
            let mut t = tlock.lock();
            ensure_task_init(&mut t, leader);
            match vm_remap_region(&mut t, a1, a2, a3, a4, a5) {
                Ok(a) => a as i64,
                Err(e) => e,
            }
        }
        32 => sys_posix_dup_common(a1 as i64, 0, false),                               // dup
        33 => {                                                                        // dup2
            let oldfd = a1 as i64;
            let newfd = a2 as i64;
            if oldfd < 0 || newfd < 0 {
                return -EBADF;
            }
            if oldfd == newfd { return newfd; }
            let tid = current_tid();
            let mut ent = {
                let Some(tlock) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
                let mut t = tlock.lock();
                ensure_task_init(&mut t, tid);
                let Some(e) = t.fd_get(oldfd as usize) else { return -EBADF; };
                if e.kind == FdKind::Empty { return -EBADF; }
                if !t.fd_ensure(newfd as usize) { return -EBADF; }
                e
            };
            let _ = close_fd_in_task(tid, newfd as usize);
            retain_fd_entry(&ent);
            ent.fd_flags = 0;
            if let Some(tlock) = TASKS.get_existing(tid) {
                if let Some(slot) = tlock.lock().fd_get_mut(newfd as usize) {
                    *slot = ent;
                }
            }
            newfd
        }
        34 => { unsafe { sched_yield() }; -EINTR }                                     // pause
        35 => {                                                                        // nanosleep
            let Some(ts) = read_user::<Timespec>(a1) else { return -EFAULT; };
            let ms = (ts.tv_sec.max(0) as u64) * 1000 + (ts.tv_nsec.max(0) as u64) / 1_000_000;
            let ticks_wait = (ms + 9) / 10;
            if ticks_wait == 0 {
                unsafe { sched_yield() };
            } else {
                let target = unsafe { sched_get_total_ticks() }.saturating_add(ticks_wait);
                while unsafe { sched_get_total_ticks() } < target {
                    unsafe {
                        sched_prepare_block_current();
                        sched_block_current_until(target);
                    }
                }
            }
            0
        }
        36 | 38 => -ENOSYS,                                                            // getitimer, setitimer
        39 => current_tgid() as i64,                                                   // getpid
        186 => current_tid() as i64,                                                   // gettid
        41 => sys_unix_socket(a1, a2, a3),                                             // socket
        42 => sys_unix_connect(a1 as i64, a2, a3),                                     // connect
        43 => sys_unix_accept(a1 as i64, a2, a3, 0),                                   // accept
        44 => {                                                                        // sendto
            if a5 != 0 { return -EISCONN; }
            sys_posix_write_at(a1 as i64, a2, a3, None)
        }
        45 => sys_posix_read_at(a1 as i64, a2, a3, None),                              // recvfrom
        46 => sys_unix_sendmsg(a1 as i64, a2, a3),                                     // sendmsg
        47 => sys_unix_recvmsg(a1 as i64, a2, a3),                                     // recvmsg
        48 => sys_unix_shutdown(a1 as i64, a2 as i32),                                 // shutdown
        49 => sys_unix_bind(a1 as i64, a2, a3),                                        // bind
        50 => sys_unix_listen(a1 as i64, a2 as i32),                                   // listen
        51 | 52 => -ENOSYS,                                                            // getsockname, getpeername
        53 => sys_unix_socketpair(a1, a2, a3, a4),                                     // socketpair
        54 => 0,                                                                       // setsockopt
        55 => -ENOSYS,                                                                 // getsockopt
        56 => {                                                                        // clone
            if (a1 & CLONE_VM) == 0 || (a1 & CLONE_THREAD) == 0 {
                return -ENOSYS;
            }
            let ptgid = current_tgid();
            let has_tls = if (a1 & CLONE_SETTLS) != 0 { 1 } else { 0 };
            let child_tid = unsafe { sched_clone_user_thread(a2, a5, has_tls) };
            if child_tid < 0 || (child_tid as usize) >= ARENA_MAX_SLOTS {
                return -EAGAIN;
            }
            let cidx = child_tid as usize;
            let Some(plock) = TASKS.get_or_alloc(ptgid) else { return -ENOMEM; };
            let Some(clock) = TASKS.get_or_alloc(cidx) else { return -ENOMEM; };
            if ptgid != cidx {
                let (mut pg, mut cg) = if ptgid < cidx {
                    (plock.lock(), clock.lock())
                } else {
                    let cg = clock.lock();
                    let pg = plock.lock();
                    (pg, cg)
                };
                ensure_task_init(&mut pg, ptgid);
                cg.copy_meta_from(&pg);
                cg.inited = true;
                cg.tgid = ptgid;
                cg.tid_address = if (a1 & CLONE_CHILD_CLEARTID) != 0 { a4 } else { 0 };
            }
            if (a1 & CLONE_PARENT_SETTID) != 0 && a3 != 0 {
                let _ = write_user(a3, &(child_tid as i32));
            }
            if (a1 & CLONE_CHILD_SETTID) != 0 && a4 != 0 {
                let _ = write_user(a4, &(child_tid as i32));
            }
            child_tid as i64
        }
        57 | 58 => {                                                                   // fork, vfork
            let ptgid = current_tgid();
            let ctid = unsafe { sched_fork_user_process() };
            if ctid < 0 || (ctid as usize) >= ARENA_MAX_SLOTS {
                return -ENOMEM;
            }
            let cidx = ctid as usize;
            let Some(plock) = TASKS.get_or_alloc(ptgid) else { return -ENOMEM; };
            let Some(clock) = TASKS.get_or_alloc(cidx) else { return -ENOMEM; };
            let mut retain_list = arena::DynVec::<FdEntry>::new();
            if ptgid != cidx {
                let (mut pg, mut cg) = if ptgid < cidx {
                    (plock.lock(), clock.lock())
                } else {
                    let cg = clock.lock();
                    let pg = plock.lock();
                    (pg, cg)
                };
                ensure_task_init(&mut pg, ptgid);
                cg.copy_meta_from(&pg);
                cg.inited = true;
                cg.tgid = cidx;
                cg.ppid = ptgid as i32;
                cg.tid_address = 0;
                for &ent in cg.fds.as_slice() {
                    if ent.kind != FdKind::Empty {
                        let _ = retain_list.push(ent);
                    }
                }
            }
            for &ent in retain_list.as_slice() {
                retain_fd_entry(&ent);
            }
            retain_list.free_mem();
            ctid as i64
        }
        59 => {                                                                        // execve (с пробросом argv и закрытием FD_CLOEXEC)
            let mut pbuf = [0u8; MAX_PATH];
            let Some(path) = read_user_cstr(a1, &mut pbuf) else { return -EFAULT; };
            if !fs::check_posix_perm(path, true, false) { return -EACCES; }
            let mut args_buf = [0u8; 512];
            let mut apos = 0usize;
            if a2 != 0 {
                for idx in 1u64..16 {
                    let Some(arg_ptr) = read_user::<u64>(a2 + idx * 8) else { break; };
                    if arg_ptr == 0 { break; }
                    let mut abuf = [0u8; 128];
                    let Some(arg) = read_user_cstr(arg_ptr, &mut abuf) else { break; };
                    let b = arg.as_bytes();
                    if apos > 0 && apos + 1 < args_buf.len() {
                        args_buf[apos] = b' ';
                        apos += 1;
                    }
                    let take = b.len().min(args_buf.len() - 1 - apos);
                    args_buf[apos..apos + take].copy_from_slice(&b[..take]);
                    apos += take;
                }
            }
            args_buf[apos] = 0;
            let new_tid = if apos > 0 {
                unsafe { crate::ffi::px_spawn_args(pbuf.as_ptr(), args_buf.as_ptr()) }
            } else {
                unsafe { px_spawn(pbuf.as_ptr()) }
            };
            if new_tid < 0 { return -ENOENT; }
            let tid = current_tid();
            if let Some(tlock) = TASKS.get_existing(tid) {
                let mut t = tlock.lock();
                for fd_idx in 0..t.fds.len() {
                    if let Some(ent) = t.fds.get(fd_idx).copied() {
                        if ent.kind != FdKind::Empty && (ent.fd_flags & FD_CLOEXEC) != 0 {
                            release_fd_entry(ent);
                            if let Some(slot) = t.fds.get_mut(fd_idx) {
                                *slot = FdEntry::empty();
                            }
                        }
                    }
                }
            }
            unsafe { sched_exit_current(0) };
            0
        }
        60 => {                                                                        // Выход из текущего потока
            let tid = current_tid();
            let ctid_addr = TASKS.get_existing(tid).map(|l| l.lock().tid_address).unwrap_or(0);
            if ctid_addr != 0 {
                let tgid = current_tgid();
                let _ = write_user(ctid_addr, &0i32);
                if let Some(key) = futex_resolve_key(ctid_addr, tgid, true) {
                    let _ = futex_wake_key(key, 1);
                }
                if let Some(key) = futex_resolve_key(ctid_addr, tgid, false) {
                    let _ = futex_wake_key(key, 1);
                }
            }
            unsafe { sched_exit_current(a1) };
            0
        }
        231 => { unsafe { sched_exit_group(a1) }; 0 }                                  // exit_group
        61 => {                                                                        // wait4
            let pid = a1 as i32;
            if pid <= 0 || (pid as usize) >= ARENA_MAX_SLOTS { return -ECHILD; }
            let code = unsafe { px_wait(pid) };
            if a2 != 0 {
                let status = ((code as i32) & 0xFF) << 8;
                let _ = write_user(a2, &status);
            }
            pid as i64
        }
        62 | 200 | 234 => {                                                            // Сигналы kill, tkill, tgkill
            let target = if num == 234 { a2 as i32 } else { a1 as i32 };
            let sig = if num == 234 { a3 as usize } else { a2 as usize };
            if target < 0 || (target as usize) >= ARENA_MAX_SLOTS { return -ESRCH; }
            if sig >= MAX_SIGNALS { return -EINVAL; }
            let Some(tlock) = TASKS.get_existing(target as usize) else { return -ESRCH; };
            let caller_root = current_is_root();
            let caller_uid = current_uid();
            let mut tgt = tlock.lock();
            if !tgt.inited { return -ESRCH; }
            if !caller_root && caller_uid != tgt.uid && caller_uid != tgt.euid {
                return -EPERM;
            }
            if sig == 0 { return 0; }
            tgt.sig_pending |= 1u64 << sig;
            0
        }
        63 => {                                                                        // uname
            let mut buf = [0u8; 390];
            let fields: [&[u8]; 5] = [b"Pillarix", b"pillarix", b"6.0.0-pillarix", b"#1 SMP Pillarix OS", b"x86_64"];
            for (idx, val) in fields.iter().enumerate() {
                let off = idx * 65;
                let n = val.len().min(64);
                buf[off..off + n].copy_from_slice(&val[..n]);
            }
            if copy_bytes_to_user(a1, &buf) { 0 } else { -EFAULT }
        }
        72 => {                                                                        // fcntl
            let fd = a1 as i64;
            if fd < 0 { return -EBADF; }
            let tid = current_tid();
            match a2 {
                F_DUPFD => sys_posix_dup_common(fd, a3 as usize, false),
                F_DUPFD_CLOEXEC => sys_posix_dup_common(fd, a3 as usize, true),
                F_GETFD => {
                    let Some(tlock) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
                    let mut t = tlock.lock();
                    ensure_task_init(&mut t, tid);
                    t.fd_get(fd as usize).map(|e| e.fd_flags as i64).unwrap_or(-EBADF)
                }
                F_SETFD => {
                    let Some(tlock) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
                    let mut t = tlock.lock();
                    ensure_task_init(&mut t, tid);
                    if let Some(slot) = t.fd_get_mut(fd as usize) {
                        slot.fd_flags = a3 as u32;
                        0
                    } else {
                        -EBADF
                    }
                }
                F_GETFL => {
                    let Some(tlock) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
                    let mut t = tlock.lock();
                    ensure_task_init(&mut t, tid);
                    t.fd_get(fd as usize).map(|e| e.flags as i64).unwrap_or(-EBADF)
                }
                F_SETFL => {
                    let Some(tlock) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
                    let mut t = tlock.lock();
                    ensure_task_init(&mut t, tid);
                    if let Some(slot) = t.fd_get_mut(fd as usize) {
                        slot.flags = a3;
                        0
                    } else {
                        -EBADF
                    }
                }
                _ => 0,
            }
        }
        73 | 76 => -ENOSYS,                                                            // flock, truncate
        74 | 75 => {                                                                   // fsync, fdatasync
            let fd = a1 as i64;
            if fd < 0 { return -EBADF; }
            let tid = current_tid();
            let valid = TASKS.get_existing(tid).and_then(|l| l.lock().fd_get(fd as usize)).is_some();
            if valid { 0 } else { -EBADF }
        }
        162 => 0,                                                                      // sync
        77 => sys_posix_ftruncate(a1 as i64, a2 as i64),                               // ftruncate
        79 => {                                                                        // getcwd
            let tid = current_tid();
            let (cwd, clen) = {
                let Some(tlock) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
                let mut t = tlock.lock();
                ensure_task_init(&mut t, tid);
                (t.cwd, t.cwd_len)
            };
            if a2 < (clen as u64 + 1) { return -ERANGE; }
            let mut kcwd = [0u8; MAX_PATH];
            kcwd[..clen].copy_from_slice(&cwd[..clen]);
            kcwd[clen] = 0;
            if !copy_bytes_to_user(a1, &kcwd[..clen + 1]) { return -EFAULT; }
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
            if let Some(tlock) = TASKS.get_or_alloc(tid) {
                let mut t = tlock.lock();
                ensure_task_init(&mut t, tid);
                t.cwd = resolved;
                t.cwd_len = rlen;
            }
            0
        }
        81 => {                                                                        // fchdir
            let fd = a1 as i64;
            if fd < 0 { return -EBADF; }
            let tid = current_tid();
            let Some(tlock) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
            let mut t = tlock.lock();
            ensure_task_init(&mut t, tid);
            let Some(ent) = t.fd_get(fd as usize) else { return -EBADF; };
            if ent.kind != FdKind::Dir { return -ENOTDIR; }
            t.cwd = ent.path;
            t.cwd_len = ent.path_len;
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
            if !check_posix_perm(path, false, true) { return -EACCES; }
            let (dir, name) = ext4::ext4_split_path(path);
            if ext4::ext4_create_dir(dir, name) == 0 {
                let _ = ext4::ext4_set_inode_meta(path, None, Some(current_uid() as u16), Some(current_gid() as u16));
                0
            } else {
                -EACCES
            }
        }
        84 | 87 => {                                                                   // rmdir, unlink
            let mut pbuf = [0u8; MAX_PATH];
            let Some(raw) = read_user_cstr(a1, &mut pbuf) else { return -EFAULT; };
            let mut resolved = [0u8; MAX_PATH];
            let rlen = match resolve_at(AT_FDCWD, raw, &mut resolved) {
                Ok(n) => n,
                Err(e) => return e,
            };
            let path = path_str(&resolved, rlen);
            if !check_posix_unlink_perm(path) { return -EACCES; }
            let r = ext4::ext4_remove(path);
            if r == 0 { 0 } else if r == -21 { -ENOTEMPTY } else { -ENOENT }
        }
        85 => sys_posix_open(AT_FDCWD, a1, O_CREAT | O_WRONLY | O_TRUNC),              // creat
        86 | 88 => -EPERM,                                                             // link, symlink
        89 => sys_posix_readlink(AT_FDCWD, a1, a2, a3),                                // readlink
        90 => {                                                                        // chmod
            let mut pbuf = [0u8; MAX_PATH];
            let Some(raw) = read_user_cstr(a1, &mut pbuf) else { return -EFAULT; };
            let mut resolved = [0u8; MAX_PATH];
            let Ok(rlen) = resolve_at(AT_FDCWD, raw, &mut resolved) else { return -ENOENT; };
            let path = path_str(&resolved, rlen);
            let Some((_, _, fuid, _)) = ext4::ext4_get_inode_meta(path) else { return -ENOENT; };
            if !current_is_root() && current_uid() as u16 != fuid { return -EPERM; }
            if ext4::ext4_set_inode_meta(path, Some((a2 as u16) & 0o7777), None, None) == 0 { 0 } else { -EIO }
        }
        91 => {                                                                        // fchmod
            let fd = a1 as i64;
            if fd < 0 { return -EBADF; }
            let tid = current_tid();
            let ent = TASKS.get_or_alloc(tid).and_then(|l| l.lock().fd_get(fd as usize)).unwrap_or(FdEntry::empty());
            if ent.kind != FdKind::File && ent.kind != FdKind::Dir { return -EBADF; }
            let path = path_str(&ent.path, ent.path_len);
            let Some((_, _, fuid, _)) = ext4::ext4_get_inode_meta(path) else { return -ENOENT; };
            if !current_is_root() && current_uid() as u16 != fuid { return -EPERM; }
            if ext4::ext4_set_inode_meta(path, Some((a2 as u16) & 0o7777), None, None) == 0 { 0 } else { -EIO }
        }
        92 | 94 => {                                                                   // chown, lchown
            let mut pbuf = [0u8; MAX_PATH];
            let Some(raw) = read_user_cstr(a1, &mut pbuf) else { return -EFAULT; };
            let mut resolved = [0u8; MAX_PATH];
            let Ok(rlen) = resolve_at(AT_FDCWD, raw, &mut resolved) else { return -ENOENT; };
            let path = path_str(&resolved, rlen);
            if !current_is_root() { return -EPERM; }
            let new_uid = if (a2 as i32) >= 0 { Some(a2 as u16) } else { None };
            let new_gid = if (a3 as i32) >= 0 { Some(a3 as u16) } else { None };
            if ext4::ext4_set_inode_meta(path, None, new_uid, new_gid) == 0 { 0 } else { -ENOENT }
        }
        93 => {                                                                        // fchown
            let fd = a1 as i64;
            if fd < 0 { return -EBADF; }
            if !current_is_root() { return -EPERM; }
            let tid = current_tid();
            let ent = TASKS.get_or_alloc(tid).and_then(|l| l.lock().fd_get(fd as usize)).unwrap_or(FdEntry::empty());
            if ent.kind != FdKind::File && ent.kind != FdKind::Dir { return -EBADF; }
            let path = path_str(&ent.path, ent.path_len);
            let new_uid = if (a2 as i32) >= 0 { Some(a2 as u16) } else { None };
            let new_gid = if (a3 as i32) >= 0 { Some(a3 as u16) } else { None };
            if ext4::ext4_set_inode_meta(path, None, new_uid, new_gid) == 0 { 0 } else { -ENOENT }
        }
        95 => {                                                                        // umask
            let tid = current_tid();
            let Some(tlock) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
            let mut t = tlock.lock();
            ensure_task_init(&mut t, tid);
            let old = t.umask;
            t.umask = (a1 as u32) & 0o777;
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
            let lim = if let Some(tlock) = TASKS.get_or_alloc(tid) {
                let mut t = tlock.lock();
                ensure_task_init(&mut t, tid);
                if a1 == 7 { t.rlimit_nofile } else { t.rlimit_as }
            } else {
                [DEFAULT_NOFILE_SOFT, DEFAULT_NOFILE_HARD]
            };
            if write_user(a2, &lim) { 0 } else { -EFAULT }
        }
        98 => {                                                                        // getrusage
            let zeros = [0u8; 144];
            if !copy_bytes_to_user(a2, &zeros) { return -EFAULT; }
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
        102 => TASKS.get_or_alloc(current_tid()).map(|l| l.lock().uid as i64).unwrap_or(0),   // getuid
        104 => TASKS.get_or_alloc(current_tid()).map(|l| l.lock().gid as i64).unwrap_or(0),   // getgid
        105 => {                                                                       // setuid
            let new_uid = a1 as u32;
            let tid = current_tid();
            let Some(l) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
            let mut t = l.lock();
            if !t.inited { t.reset(tid); }
            if t.euid == 0 {
                t.uid = new_uid;
                t.euid = new_uid;
                0
            } else if new_uid == t.uid || new_uid == t.euid {
                t.euid = new_uid;
                0
            } else {
                -EPERM
            }
        }
        106 => {                                                                       // setgid
            let new_gid = a1 as u32;
            let tid = current_tid();
            let Some(l) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
            let mut t = l.lock();
            if !t.inited { t.reset(tid); }
            if t.euid == 0 {
                t.gid = new_gid;
                t.egid = new_gid;
                0
            } else if new_gid == t.gid || new_gid == t.egid {
                t.egid = new_gid;
                0
            } else {
                -EPERM
            }
        }
        107 => TASKS.get_or_alloc(current_tid()).map(|l| l.lock().euid as i64).unwrap_or(0),  // geteuid
        108 => TASKS.get_or_alloc(current_tid()).map(|l| l.lock().egid as i64).unwrap_or(0),  // getegid
        109 => {                                                                       // setpgid
            let cur = current_tid();
            let target = if a1 == 0 { cur } else { a1 as usize };
            if target >= ARENA_MAX_SLOTS { return -ESRCH; }
            let caller_root = current_is_root();
            let Some(l) = TASKS.get_existing(target) else { return -ESRCH; };
            let mut tgt = l.lock();
            if !tgt.inited { return -ESRCH; }
            if target != cur && !caller_root && tgt.ppid != cur as i32 {
                return -EPERM;
            }
            tgt.pgid = if a2 == 0 { target as i32 } else { a2 as i32 };
            0
        }
        110 => TASKS.get_or_alloc(current_tid()).map(|l| l.lock().ppid as i64).unwrap_or(0),  // getppid
        111 => TASKS.get_or_alloc(current_tid()).map(|l| l.lock().pgid as i64).unwrap_or(1),  // getpgrp
        112 => {                                                                       // setsid
            let tid = current_tid();
            if let Some(l) = TASKS.get_or_alloc(tid) {
                let mut t = l.lock();
                t.sid = tid as i32;
                t.pgid = tid as i32;
            }
            tid as i64
        }
        113 => {                                                                       // setreuid
            let ruid = a1 as i32;
            let euid = a2 as i32;
            let tid = current_tid();
            let Some(l) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
            let mut t = l.lock();
            if !t.inited { t.reset(tid); }
            let is_root = t.euid == 0;
            if ruid >= 0 && !is_root && (ruid as u32) != t.uid && (ruid as u32) != t.euid { return -EPERM; }
            if euid >= 0 && !is_root && (euid as u32) != t.uid && (euid as u32) != t.euid { return -EPERM; }
            if ruid >= 0 { t.uid = ruid as u32; }
            if euid >= 0 { t.euid = euid as u32; }
            0
        }
        114 => {                                                                       // setregid
            let rgid = a1 as i32;
            let egid = a2 as i32;
            let tid = current_tid();
            let Some(l) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
            let mut t = l.lock();
            if !t.inited { t.reset(tid); }
            let is_root = t.euid == 0;
            if rgid >= 0 && !is_root && (rgid as u32) != t.gid && (rgid as u32) != t.egid { return -EPERM; }
            if egid >= 0 && !is_root && (egid as u32) != t.gid && (egid as u32) != t.egid { return -EPERM; }
            if rgid >= 0 { t.gid = rgid as u32; }
            if egid >= 0 { t.egid = egid as u32; }
            0
        }
        121 => {                                                                       // getpgid
            let target = if a1 == 0 { current_tid() } else { a1 as usize };
            TASKS.get_or_alloc(target).map(|l| l.lock().pgid as i64).unwrap_or(-ESRCH)
        }
        124 => {                                                                       // getsid
            let target = if a1 == 0 { current_tid() } else { a1 as usize };
            TASKS.get_or_alloc(target).map(|l| l.lock().sid as i64).unwrap_or(-ESRCH)
        }
        131 | 157 => 0,                                                                // sigaltstack, prctl
        160 => {                                                                       // setrlimit
            let Some(lim) = read_user::<[u64; 2]>(a2) else { return -EFAULT; };
            if lim[0] > lim[1] { return -EINVAL; }
            if a1 == 7 || a1 == 9 {
                let tid = current_tid();
                let Some(tlock) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
                let mut t = tlock.lock();
                ensure_task_init(&mut t, tid);
                let cur_hard = if a1 == 7 { t.rlimit_nofile[1] } else { t.rlimit_as[1] };
                if t.euid != 0 && lim[1] > cur_hard { return -EPERM; }
                if a1 == 7 { t.rlimit_nofile = lim; } else { t.rlimit_as = lim; }
            }
            0
        }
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
        158 => match a1 {                                                              // Константы arch_prctl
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
            let is_private = (a2 & FUTEX_PRIVATE_FLAG) != 0;
            let tgid = current_tgid();
            if op == FUTEX_WAIT || op == FUTEX_WAIT_BITSET {
                let Some(key) = futex_resolve_key(a1, tgid, is_private) else {
                    return -EFAULT;
                };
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
                    // Сначала сбрасываем wake_pending, затем регистрируем ожидающего:
                    // исключает lost-wakeup между futex_wake_key и sched_block_current.
                    unsafe { sched_prepare_block_current() };
                    futex_register_waiter(tid, key);
                    let Some(cur) = read_user::<u32>(a1) else {
                        futex_unregister_waiter(tid, key);
                        return -EFAULT;
                    };
                    if cur != a3 as u32 {
                        futex_unregister_waiter(tid, key);
                        return -EAGAIN;
                    }
                    if let Some(limit) = timeout_ticks {
                        unsafe { sched_block_current_until(start + limit) };
                    } else {
                        unsafe { sched_block_current() };
                    }

                    if !arena::futex_is_waiting(tid, key) {
                        return 0;
                    }
                    if let Some(limit) = timeout_ticks {
                        if unsafe { sched_get_total_ticks() }.saturating_sub(start) >= limit {
                            futex_unregister_waiter(tid, key);
                            return -ETIMEDOUT;
                        }
                    }
                }
            } else if op == FUTEX_WAKE || op == FUTEX_WAKE_BITSET {
                let Some(key) = futex_resolve_key(a1, tgid, is_private) else {
                    return -EFAULT;
                };
                futex_wake_key(key, a3 as usize)
            } else if op == FUTEX_REQUEUE || op == FUTEX_CMP_REQUEUE {
                let Some(key1) = futex_resolve_key(a1, tgid, is_private) else {
                    return -EFAULT;
                };
                let Some(key2) = futex_resolve_key(a5, tgid, is_private) else {
                    return -EFAULT;
                };
                if op == FUTEX_CMP_REQUEUE {
                    let Some(cur) = read_user::<u32>(a1) else { return -EFAULT; };
                    if cur != a6 as u32 {
                        return -EAGAIN;
                    }
                }
                futex_requeue_key(key1, key2, a3 as usize, a4 as usize)
            } else if op == FUTEX_WAKE_OP {
                if a5 == 0 || (a5 & 3) != 0 || unsafe { crate::ffi::user_ptr_ok_write(a5, 4) } == 0 {
                    return -EFAULT;
                }
                let Some(key1) = futex_resolve_key(a1, tgid, is_private) else {
                    return -EFAULT;
                };
                let Some(key2) = futex_resolve_key(a5, tgid, is_private) else {
                    return -EFAULT;
                };
                let encoded = a6 as u32;
                let fop = (encoded >> 28) & 0x7;
                let fcmp = (encoded >> 24) & 0xF;
                let mut oparg = ((encoded << 8) as i32) >> 20;
                let cmparg = ((encoded << 20) as i32) >> 20;
                if (encoded & (8u32 << 28)) != 0 {
                    oparg = 1i32 << (oparg & 31);
                }
                let oparg_u = oparg as u32;
                let oldval = {
                    let _smap = SmapGuard::new();
                    let atom = unsafe { &*(a5 as *const core::sync::atomic::AtomicU32) };
                    let ord = core::sync::atomic::Ordering::SeqCst;
                    match fop {
                        0 => atom.swap(oparg_u, ord),
                        1 => atom.fetch_add(oparg_u, ord),
                        2 => atom.fetch_or(oparg_u, ord),
                        3 => atom.fetch_and(!oparg_u, ord),
                        4 => atom.fetch_xor(oparg_u, ord),
                        _ => return -ENOSYS,
                    }
                };
                let old_i = oldval as i32;
                let woken1 = futex_wake_key(key1, a3 as usize);
                let do_wake2 = match fcmp {
                    0 => old_i == cmparg,
                    1 => old_i != cmparg,
                    2 => old_i < cmparg,
                    3 => old_i <= cmparg,
                    4 => old_i > cmparg,
                    5 => old_i >= cmparg,
                    _ => return -ENOSYS,
                };
                let woken2 = if do_wake2 {
                    futex_wake_key(key2, a4 as usize)
                } else {
                    0
                };
                woken1 + woken2
            } else {
                dbg_str("[posix] futex UNIMPL op=");
                dbg_hex(a2);
                dbg_putc(b'\n');
                -ENOSYS
            }
        }
        217 => {                                                                       // getdents64
            let fd = a1 as i64;
            if fd < 0 { return -EBADF; }
            let tid = current_tid();
            let ent = {
                let Some(tlock) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
                let mut t = tlock.lock();
                ensure_task_init(&mut t, tid);
                t.fd_get(fd as usize).unwrap_or(FdEntry::empty())
            };
            if ent.kind != FdKind::Dir { return -ENOTDIR; }
            if a3 == 0 { return 0; }
            let Ok(out_len) = usize::try_from(a3) else { return -EFAULT; };
            if !user_range_writable(a2, a3) { return -EFAULT; }
            let Some(mut kbuf) = KernelBuf::new_zeroed(out_len) else { return -ENOMEM; };
            let new_idx = {
                let out = kbuf.as_mut_slice();
                let mut io = EXT4_IO.lock();
                let dir_path = path_str(&ent.path, ent.path_len);
                let cnt = ext4::ext4_list_dir(dir_path, &mut io.dir_items);
                if cnt <= 0 || ent.offset >= cnt as usize {
                    (ent.offset, 0usize)
                } else {
                    let mut pos = 0usize;
                    let mut idx = ent.offset;
                    while idx < cnt as usize {
                        let nlen = io.dir_items[idx].name.iter().position(|&b| b == 0).unwrap_or(0);
                        let reclen = (19 + nlen + 1 + 7) & !7;
                        if pos + reclen > out.len() { break; }
                        let ino = (idx + 1) as u64;
                        let d_off = (idx + 1) as i64;
                        let d_type = if io.dir_items[idx].file_type == 2 { 4u8 } else { 8u8 };
                        out[pos..pos + 8].copy_from_slice(&ino.to_le_bytes());
                        out[pos + 8..pos + 16].copy_from_slice(&d_off.to_le_bytes());
                        out[pos + 16..pos + 18].copy_from_slice(&(reclen as u16).to_le_bytes());
                        out[pos + 18] = d_type;
                        out[pos + 19..pos + 19 + nlen].copy_from_slice(&io.dir_items[idx].name[..nlen]);
                        out[pos + 19 + nlen..pos + reclen].fill(0);
                        pos += reclen;
                        idx += 1;
                    }
                    (idx, pos)
                }
            };
            if new_idx.1 > 0 && !copy_bytes_to_user(a2, &kbuf.as_slice()[..new_idx.1]) {
                return -EFAULT;
            }
            if let Some(tlock) = TASKS.get_existing(tid) {
                if let Some(slot) = tlock.lock().fd_get_mut(fd as usize) {
                    slot.offset = new_idx.0;
                }
            }
            new_idx.1 as i64
        }
        218 => {                                                                       // set_tid_address
            let tid = current_tid();
            if let Some(l) = TASKS.get_or_alloc(tid) {
                l.lock().tid_address = a1;
            }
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
            if ticks_wait == 0 {
                unsafe { sched_yield() };
            } else {
                let target = unsafe { sched_get_total_ticks() }.saturating_add(ticks_wait);
                while unsafe { sched_get_total_ticks() } < target {
                    unsafe {
                        sched_prepare_block_current();
                        sched_block_current_until(target);
                    }
                }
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
            if !check_posix_perm(path, false, true) { return -EACCES; }
            let (dir, name) = ext4::ext4_split_path(path);
            if ext4::ext4_create_dir(dir, name) == 0 {
                let _ = ext4::ext4_set_inode_meta(path, None, Some(current_uid() as u16), Some(current_gid() as u16));
                0
            } else {
                -EACCES
            }
        }
        260 => {                                                                       // fchownat
            let mut pbuf = [0u8; MAX_PATH];
            let Some(raw) = read_user_cstr(a2, &mut pbuf) else { return -EFAULT; };
            let mut resolved = [0u8; MAX_PATH];
            let Ok(rlen) = resolve_at(a1 as i64, raw, &mut resolved) else { return -ENOENT; };
            if !current_is_root() { return -EPERM; }
            let new_uid = if (a3 as i32) >= 0 { Some(a3 as u16) } else { None };
            let new_gid = if (a4 as i32) >= 0 { Some(a4 as u16) } else { None };
            if ext4::ext4_set_inode_meta(path_str(&resolved, rlen), None, new_uid, new_gid) == 0 { 0 } else { -ENOENT }
        }
        268 => {                                                                       // fchmodat
            let mut pbuf = [0u8; MAX_PATH];
            let Some(raw) = read_user_cstr(a2, &mut pbuf) else { return -EFAULT; };
            let mut resolved = [0u8; MAX_PATH];
            let Ok(rlen) = resolve_at(a1 as i64, raw, &mut resolved) else { return -ENOENT; };
            let path = path_str(&resolved, rlen);
            let Some((_, _, fuid, _)) = ext4::ext4_get_inode_meta(path) else { return -ENOENT; };
            if !current_is_root() && current_uid() as u16 != fuid { return -EPERM; }
            if ext4::ext4_set_inode_meta(path, Some((a3 as u16) & 0o7777), None, None) == 0 { 0 } else { -EIO }
        }
        280 => -ENOSYS,                                                                // utimensat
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
            if !check_posix_unlink_perm(path) { return -EACCES; }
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
        271 => {                                                                       // ppoll
            let timeout_ms = if a3 == 0 {
                -1i64
            } else if let Some(ts) = read_user::<Timespec>(a3) {
                (ts.tv_sec.max(0) * 1000).saturating_add(ts.tv_nsec.max(0) / 1_000_000)
            } else {
                return -EFAULT;
            };
            sys_posix_poll(a1, a2, timeout_ms)
        }
        288 => sys_unix_accept(a1 as i64, a2, a3, a4),                                 // accept4
        292 => {                                                                       // dup3
            let oldfd = a1 as i64;
            let newfd = a2 as i64;
            if oldfd == newfd { return -EINVAL; }
            if oldfd < 0 || newfd < 0 {
                return -EBADF;
            }
            let tid = current_tid();
            let mut ent = {
                let Some(tlock) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
                let mut t = tlock.lock();
                ensure_task_init(&mut t, tid);
                let Some(e) = t.fd_get(oldfd as usize) else { return -EBADF; };
                if e.kind == FdKind::Empty { return -EBADF; }
                if !t.fd_ensure(newfd as usize) { return -EBADF; }
                e
            };
            let _ = close_fd_in_task(tid, newfd as usize);
            retain_fd_entry(&ent);
            ent.fd_flags = if (a3 & O_CLOEXEC) != 0 { FD_CLOEXEC } else { 0 };
            if let Some(tlock) = TASKS.get_existing(tid) {
                if let Some(slot) = tlock.lock().fd_get_mut(newfd as usize) {
                    *slot = ent;
                }
            }
            newfd
        }
        284 => sys_posix_eventfd(a1, 0),                                               // eventfd
        290 => sys_posix_eventfd(a1, a2),                                              // eventfd2
        293 => sys_posix_pipe(a1, a2),                                                 // pipe2
        302 => {                                                                       // prlimit64
            let tid = current_tid();
            let Some(tlock) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
            let mut t = tlock.lock();
            ensure_task_init(&mut t, tid);
            if a4 != 0 {
                let lim = if a2 == 7 { t.rlimit_nofile } else { t.rlimit_as };
                if !write_user(a4, &lim) { return -EFAULT; }
            }
            if a3 != 0 {
                let Some(lim) = read_user::<[u64; 2]>(a3) else { return -EFAULT; };
                if lim[0] > lim[1] { return -EINVAL; }
                let cur_hard = if a2 == 7 { t.rlimit_nofile[1] } else { t.rlimit_as[1] };
                if t.euid != 0 && lim[1] > cur_hard { return -EPERM; }
                if a2 == 7 { t.rlimit_nofile = lim; }
                else { t.rlimit_as = lim; }
            }
            0
        }
        273 => if a1 == 0 || unsafe { crate::ffi::user_ptr_ok(a1, a2.max(1)) } != 0 { 0 } else { -EFAULT }, // set_robust_list
        204 | 274 | 324 | 332 | 334 => -ENOSYS,                                              // Заглушки sched_getaffinity, get_robust_list, statx, rseq
        319 => sys_posix_memfd_create(a1, a2),                                         // memfd_create
        318 => {                                                                       // getrandom
            if a2 == 0 { return 0; }
            if a1 == 0 || unsafe { crate::ffi::user_ptr_ok_write(a1, a2) } == 0 { return -EFAULT; }
            let mut rem = a2 as usize;
            let mut off = 0usize;
            let mut chunk = [0u8; 256];
            while rem > 0 {
                let take = rem.min(chunk.len());
                fill_random_bytes(&mut chunk[..take]);
                if !copy_bytes_to_user(a1 + off as u64, &chunk[..take]) {
                    return if off > 0 { off as i64 } else { -EFAULT };
                }
                off += take;
                rem -= take;
            }
            off as i64
        }
        _ => {
            dbg_str("[posix] UNIMPL sys=");
            dbg_hex(num);
            dbg_putc(b'\n');
            -ENOSYS
        }
    }
}
