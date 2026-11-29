use core::mem::size_of;
use crate::ffi::{sched_block_current, sched_block_current_until, sched_get_total_ticks, sched_prepare_block_current, sched_wake_task, sched_yield};
use super::constants::*;
use super::types::*;
use super::uaccess::*;
use super::fs::{alloc_fd_in_task, close_fd_locked};
use super::{current_tid, ensure_task_init};

pub(in crate::posix) fn wake_poll_waiters_locked(tbl: &mut PosixTable) {
    for tid in 0..MAX_TASKS {
        if tbl.poll_waiters[tid] {
            tbl.poll_waiters[tid] = false;
            let _ = unsafe { sched_wake_task(tid as i32) };
        }
    }
}


pub(in crate::posix) fn futex_wake_locked(tbl: &mut PosixTable, uaddr: u64, max_wake: usize) -> i64 {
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


pub(in crate::posix) fn sys_posix_pipe(fds_ptr: u64, flags: u64) -> i64 {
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

pub(in crate::posix) fn sys_posix_poll(fds_ptr: u64, nfds: u64, timeout_ms: i64) -> i64 {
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
                    FdKind::Dir | FdKind::MemFd => {
                        pfd.revents = pfd.events & (POLLIN | POLLOUT);
                    }
                    FdKind::UnixSock => {
                        let sid = ent.aux_id;
                        if sid < MAX_UNIX_SOCKS && tbl.socks[sid].used {
                            let sk = &tbl.socks[sid];
                            match sk.state {
                                UnixSockState::Listening => {
                                    if sk.accept_len > 0 {
                                        pfd.revents |= pfd.events & POLLIN;
                                    }
                                }
                                UnixSockState::Connected => {
                                    if sk.rx_len > 0 || sk.passed_len > 0 || sk.peer_closed {
                                        pfd.revents |= pfd.events & POLLIN;
                                    }
                                    if sk.peer_closed {
                                        pfd.revents |= POLLHUP;
                                    } else if sk.peer < MAX_UNIX_SOCKS && tbl.socks[sk.peer].rx_len < UNIX_BUF_SIZE {
                                        pfd.revents |= pfd.events & POLLOUT;
                                    }
                                }
                                _ => {}
                            }
                        } else {
                            pfd.revents = POLLNVAL;
                        }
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


pub(in crate::posix) fn sys_posix_eventfd(initval: u64, flags: u64) -> i64 {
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

