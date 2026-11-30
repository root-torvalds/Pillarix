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
use constants::*;
use fs::*;
use ipc::*;
use mm::*;
use net::*;
use types::*;
use uaccess::*;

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
                let _ = close_fd_locked(&mut tbl, idx, fd);
            }
        }
        tbl.tasks[idx].inited = false;
    }
}

pub(in crate::posix) fn current_tid() -> usize {
    let tid = unsafe { sched_current_tid() };
    if tid >= 0 && (tid as usize) < MAX_TASKS {
        tid as usize
    } else {
        0
    }
}

pub(in crate::posix) fn current_tgid() -> usize {
    let tgid = unsafe { sched_current_tgid() };
    if tgid >= 0 && (tgid as usize) < MAX_TASKS {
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
                FdKind::UnixSock => {
                    st.st_mode = 0o140600;
                    st.st_blksize = 4096;
                }
                FdKind::MemFd => {
                    let tbl = POSIX_LOCK.lock();
                    st.st_mode = 0o100600;
                    st.st_size = tbl.memfds[ent.aux_id].size as i64;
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
            if ent.kind != FdKind::File && ent.kind != FdKind::MemFd { return -EBADF; }
            let size = if ent.kind == FdKind::MemFd {
                tbl.memfds[ent.aux_id].size as i64
            } else {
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
            let shared = (a4 & MAP_SHARED) != 0;
            let fixed = (a4 & MAP_FIXED) != 0;
            let anon = (a4 & MAP_ANONYMOUS) != 0;
            let fd = a5 as i32 as i64;
            let file_off = a6 as usize;
            let leader = current_tgid();
            let mut tbl = POSIX_LOCK.lock();
            ensure_task_init(&mut tbl.tasks[leader], leader);
            if !anon && shared && fd >= 0 && (fd as usize) < MAX_FDS {
                let ent = tbl.tasks[leader].fds[fd as usize];
                if ent.kind == FdKind::MemFd && ent.aux_id < MAX_MEMFDS {
                    let m = tbl.memfds[ent.aux_id];
                    if !m.used || m.aligned_ptr == 0 || file_off + (len as usize) > m.cap {
                        return -EINVAL;
                    }
                    let map_addr = (m.aligned_ptr + file_off) as *mut u8;
                    if unsafe { vm_map_user(map_addr, len, 0) } != 0 {
                        return -ENOMEM;
                    }
                    return map_addr as u64 as i64;
                }
            }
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
                } else if ent.kind == FdKind::MemFd && ent.aux_id < MAX_MEMFDS {
                    let m = tbl.memfds[ent.aux_id];
                    if m.used && m.aligned_ptr != 0 && file_off < m.size {
                        let avail = m.size - file_off;
                        let copy_n = avail.min(a2 as usize).min(len as usize);
                        unsafe {
                            let src = core::slice::from_raw_parts((m.aligned_ptr + file_off) as *const u8, copy_n);
                            let dst = core::slice::from_raw_parts_mut(addr as *mut u8, copy_n);
                            dst.copy_from_slice(src);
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
            let r = vm_free_region(&mut tbl.tasks[leader], a1, a2);
            if r < 0 {
                for m in tbl.memfds.iter() {
                    if m.used && m.aligned_ptr != 0 {
                        let base = m.aligned_ptr as u64;
                        if a1 >= base && a1 < base + (m.cap as u64) {
                            return 0;
                        }
                    }
                }
            }
            r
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
                            let (sw, sh) = unsafe { (g_screen_w, g_screen_h) };
                            WinSize { ws_row: (sh / 20) as u16, ws_col: (sw / 10) as u16, ws_xpixel: sw as u16, ws_ypixel: sh as u16 }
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
                        FdKind::UnixSock => {
                            let sk = &tbl.socks[ent.aux_id];
                            match sk.state {
                                UnixSockState::Listening => sk.accept_len > 0,
                                UnixSockState::Connected => sk.rx_len > 0 || sk.passed_len > 0 || sk.peer_closed,
                                _ => false,
                            }
                        }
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
        25 => {                                                                        // mremap
            let leader = current_tgid();
            let mut tbl = POSIX_LOCK.lock();
            ensure_task_init(&mut tbl.tasks[leader], leader);
            match vm_remap_region(&mut tbl.tasks[leader], a1, a2, a3, a4, a5) {
                Ok(a) => a as i64,
                Err(e) => e,
            }
        }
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
            retain_fd_entry_locked(&mut tbl, &ent);
            ent.fd_flags = 0;
            tbl.tasks[tid].fds[newfd as usize] = ent;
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
        36 | 38 => 0,                                                                  // getitimer, setitimer
        39 => current_tgid() as i64,                                                   // getpid
        186 => current_tid() as i64,                                                   // gettid
        41 => sys_unix_socket(a1, a2, a3),                                             // socket
        42 => sys_unix_connect(a1 as i64, a2, a3),                                     // connect
        43 => sys_unix_accept(a1 as i64, a2, a3, 0),                                   // accept
        44 => {                                                                        // sendto
            if a5 != 0 { return -EISCONN; }
            sys_posix_write_at(a1 as i64, a2, a3, None)
        }
        45 => {                                                                        // recvfrom
            sys_posix_read_at(a1 as i64, a2, a3, None)
        }
        46 => sys_unix_sendmsg(a1 as i64, a2, a3),                                     // sendmsg
        47 => sys_unix_recvmsg(a1 as i64, a2, a3),                                     // recvmsg
        48 => sys_unix_shutdown(a1 as i64, a2 as i32),                                 // shutdown
        49 => sys_unix_bind(a1 as i64, a2, a3),                                        // bind
        50 => sys_unix_listen(a1 as i64, a2 as i32),                                   // listen
        51 | 52 => 0,                                                                  // getsockname, getpeername
        53 => sys_unix_socketpair(a1, a2, a3, a4),                                     // socketpair
        54 | 55 => 0,                                                                  // setsockopt, getsockopt
        56 => {                                                                        // clone
            if (a1 & CLONE_VM) == 0 || (a1 & CLONE_THREAD) == 0 {
                return -ENOSYS;
            }
            let _ptid = current_tid();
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
        57 | 58 => {                                                                   // fork, vfork
            let ptgid = current_tgid();
            let ctid = unsafe { sched_fork_user_process() };
            if ctid < 0 || (ctid as usize) >= MAX_TASKS {
                return -ENOMEM;
            }
            let cidx = ctid as usize;
            let mut tbl = POSIX_LOCK.lock();
            ensure_task_init(&mut tbl.tasks[ptgid], ptgid);
            let parent_copy = tbl.tasks[ptgid];
            tbl.tasks[cidx] = parent_copy;
            tbl.tasks[cidx].inited = true;
            tbl.tasks[cidx].tgid = cidx;
            tbl.tasks[cidx].ppid = ptgid as i32;
            tbl.tasks[cidx].tid_address = 0;
            for fd in 0..MAX_FDS {
                let ent = tbl.tasks[cidx].fds[fd];
                if ent.kind != FdKind::Empty {
                    retain_fd_entry_locked(&mut tbl, &ent);
                }
            }
            ctid as i64
        }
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
        73 | 74 | 75 | 76 | 162 => 0,                                                  // flock, fsync, fdatasync, truncate, sync
        77 => sys_posix_ftruncate(a1 as i64, a2 as i64),                               // ftruncate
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
            if oldfd < 0 || newfd < 0 || (oldfd as usize) >= MAX_FDS || (newfd as usize) >= MAX_FDS {
                return -EBADF;
            }
            let tid = current_tid();
            let mut tbl = POSIX_LOCK.lock();
            ensure_task_init(&mut tbl.tasks[tid], tid);
            let mut ent = tbl.tasks[tid].fds[oldfd as usize];
            if ent.kind == FdKind::Empty { return -EBADF; }
            let _ = close_fd_locked(&mut tbl, tid, newfd as usize);
            retain_fd_entry_locked(&mut tbl, &ent);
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
        319 => sys_posix_memfd_create(a1, a2),                                         // memfd_create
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


