use core::mem::size_of;
use crate::ffi::{
    sched_block_current, sched_block_current_until, sched_get_total_ticks,
    sched_prepare_block_current,
};
use super::arena::{DynVec, set_poll_waiter};
use super::constants::*;
use super::fs::{alloc_fd_in_task, close_fd_in_task, release_fd_entry};
use super::types::*;
use super::uaccess::*;
use super::{current_tid, ensure_task_init};

const POLL_STACK_CAP: usize = 64;
const POLL_MAX_NFDS: usize = 4096;

pub(in crate::posix) fn sys_posix_pipe(fds_ptr: u64, flags: u64) -> i64 {
    let tid = current_tid();
    let pid = match PIPES.alloc_slot(
        |p| p.used,
        |p| {
            *p = PipeChan::empty();
            p.used = true;
            p.readers = 1;
            p.writers = 1;
        },
    ) {
        Some(i) => i,
        None => return -EMFILE,
    };

    let clo = if (flags & O_CLOEXEC) != 0 { FD_CLOEXEC } else { 0 };
    let mut rfd_ent = FdEntry::empty();
    rfd_ent.kind = FdKind::PipeRead;
    rfd_ent.flags = flags;
    rfd_ent.fd_flags = clo;
    rfd_ent.aux_id = pid;

    let mut wfd_ent = FdEntry::empty();
    wfd_ent.kind = FdKind::PipeWrite;
    wfd_ent.flags = flags;
    wfd_ent.fd_flags = clo;
    wfd_ent.aux_id = pid;

    let (rfd, wfd) = {
        let Some(tlock) = TASKS.get_or_alloc(tid) else {
            if let Some(pl) = PIPES.get_existing(pid) {
                pl.lock().used = false;
            }
            return -ENOMEM;
        };
        let mut t = tlock.lock();
        ensure_task_init(&mut t, tid);

        let Some(rfd) = alloc_fd_in_task(&mut t, 3) else {
            if let Some(pl) = PIPES.get_existing(pid) {
                pl.lock().used = false;
            }
            return -EMFILE;
        };
        if let Some(slot) = t.fd_get_mut(rfd) {
            *slot = rfd_ent;
        }

        let Some(wfd) = alloc_fd_in_task(&mut t, rfd + 1) else {
            if let Some(slot) = t.fd_get_mut(rfd) {
                *slot = FdEntry::empty();
            }
            if let Some(pl) = PIPES.get_existing(pid) {
                pl.lock().used = false;
            }
            return -EMFILE;
        };
        if let Some(slot) = t.fd_get_mut(wfd) {
            *slot = wfd_ent;
        }
        (rfd, wfd)
    };

    let pair = [rfd as i32, wfd as i32];
    if !write_user(fds_ptr, &pair) {
        let _ = close_fd_in_task(tid, rfd);
        let _ = close_fd_in_task(tid, wfd);
        return -EFAULT;
    }
    0
}

fn unregister_poll_targets(tid: usize, ents: &[(FdKind, usize)]) {
    for &(kind, aux) in ents {
        match kind {
            FdKind::PipeRead | FdKind::PipeWrite => {
                if let Some(pl) = PIPES.get_existing(aux) {
                    pl.lock().waiters.remove(tid);
                }
            }
            FdKind::UnixSock => {
                let peer_opt = if let Some(sl) = UNIX_SOCKS.get_existing(aux) {
                    let mut sk = sl.lock();
                    sk.waiters.remove(tid);
                    if sk.state == UnixSockState::Connected && !sk.peer_closed {
                        Some(sk.peer)
                    } else {
                        None
                    }
                } else {
                    None
                };
                if let Some(pid) = peer_opt {
                    if let Some(pl) = UNIX_SOCKS.get_existing(pid) {
                        pl.lock().waiters.remove(tid);
                    }
                }
            }
            _ => {}
        }
    }
    set_poll_waiter(tid, false);
}

pub(in crate::posix) fn sys_posix_poll(fds_ptr: u64, nfds: u64, timeout_ms: i64) -> i64 {
    if nfds as usize > POLL_MAX_NFDS {
        return -EINVAL;
    }
    if nfds == 0 {
        if timeout_ms > 0 {
            let ticks_wait = timeout_ms as u64;
            let start = unsafe { sched_get_total_ticks() };
            let target = start.saturating_add(ticks_wait);
            loop {
                let now = unsafe { sched_get_total_ticks() };
                if now >= target {
                    break;
                }
                unsafe {
                    sched_prepare_block_current();
                    sched_block_current_until(target);
                }
            }
        }
        return 0;
    }

    let n = nfds as usize;
    if n.checked_mul(size_of::<PollFd>()).is_none() {
        return -EINVAL;
    }
    let tid = current_tid();
    let start_ticks = unsafe { sched_get_total_ticks() };
    let wait_ticks = if timeout_ms < 0 {
        u64::MAX
    } else {
        timeout_ms as u64
    };

    // Быстрый стек для nfds <= 64, динамический DynVec для произвольного nfds > 64.
    let mut stack_pfds = [PollFd { fd: -1, events: 0, revents: 0 }; POLL_STACK_CAP];
    let mut stack_ents = [(FdKind::Empty, 0usize); POLL_STACK_CAP];
    let mut dyn_pfds = DynVec::<PollFd>::new();
    let mut dyn_ents = DynVec::<(FdKind, usize)>::new();

    if n > POLL_STACK_CAP {
        if !dyn_pfds.ensure_len(n, PollFd { fd: -1, events: 0, revents: 0 })
            || !dyn_ents.ensure_len(n, (FdKind::Empty, 0usize))
        {
            dyn_pfds.free_mem();
            dyn_ents.free_mem();
            return -ENOMEM;
        }
    }

    let ret = loop {
        let (pfds, ents): (&mut [PollFd], &mut [(FdKind, usize)]) = if n <= POLL_STACK_CAP {
            (&mut stack_pfds[..n], &mut stack_ents[..n])
        } else {
            (dyn_pfds.as_mut_slice(), dyn_ents.as_mut_slice())
        };

        for e in ents.iter_mut() {
            *e = (FdKind::Empty, 0usize);
        }

        let mut need_global_poll = false;
        let total_bytes = n * size_of::<PollFd>();
        let pfds_bytes_mut = unsafe {
            core::slice::from_raw_parts_mut(pfds.as_mut_ptr() as *mut u8, total_bytes)
        };
        if !copy_bytes_from_user(fds_ptr, pfds_bytes_mut) {
            break -EFAULT;
        }

        {
            let Some(tlock) = TASKS.get_or_alloc(tid) else {
                break -ENOMEM;
            };
            let mut t = tlock.lock();
            ensure_task_init(&mut t, tid);
            for i in 0..n {
                let fd = pfds[i].fd;
                if fd >= 0 {
                    if let Some(ent) = t.fd_get(fd as usize) {
                        ents[i] = (ent.kind, ent.aux_id);
                    }
                }
            }
        }

        unsafe { sched_prepare_block_current() };
        // Регистрируем глобального ожидающего ДО сканирования fd, чтобы не терять события,
        // пришедшие во время проверки (lost-wakeup).
        set_poll_waiter(tid, true);

        let mut ready = 0i64;
        for i in 0..n {
            let mut pfd = pfds[i];
            pfd.revents = 0;
            if pfd.fd < 0 {
                pfds[i] = pfd;
                continue;
            }
            let (ent_kind, ent_aux) = ents[i];
            match ent_kind {
                FdKind::Empty => pfd.revents = POLLNVAL,
                FdKind::Stdout
                | FdKind::Stderr
                | FdKind::DevNull
                | FdKind::DevZero
                | FdKind::DevUrandom
                | FdKind::File => {
                    pfd.revents = pfd.events & (POLLIN | POLLOUT);
                }
                FdKind::Stdin => {
                    if crate::syscall::tty_capture_active() {
                        pfd.revents = pfd.events & POLLIN;
                    } else {
                        need_global_poll = true;
                    }
                }
                FdKind::PipeRead => {
                    if let Some(pl) = PIPES.get_existing(ent_aux) {
                        let mut p = pl.lock();
                        if p.len > 0 {
                            pfd.revents |= pfd.events & POLLIN;
                        }
                        if p.writers == 0 {
                            pfd.revents |= POLLHUP;
                        }
                        if pfd.revents == 0 {
                            p.waiters.add(tid);
                        }
                    } else {
                        pfd.revents = POLLNVAL;
                    }
                }
                FdKind::EventFd => {
                    if let Some(el) = EVENTFDS.get_existing(ent_aux) {
                        let e = el.lock();
                        if e.counter > 0 {
                            pfd.revents |= pfd.events & POLLIN;
                        }
                        if e.counter < u64::MAX - 1 {
                            pfd.revents |= pfd.events & POLLOUT;
                        }
                        if pfd.revents == 0 {
                            need_global_poll = true;
                        }
                    } else {
                        pfd.revents = POLLNVAL;
                    }
                }
                FdKind::PipeWrite => {
                    if let Some(pl) = PIPES.get_existing(ent_aux) {
                        let mut p = pl.lock();
                        if p.readers == 0 {
                            pfd.revents |= POLLERR;
                        } else if p.len < PIPE_BUF_SIZE {
                            pfd.revents |= pfd.events & POLLOUT;
                        }
                        if pfd.revents == 0 {
                            p.waiters.add(tid);
                        }
                    } else {
                        pfd.revents = POLLNVAL;
                    }
                }
                FdKind::PtyMaster => {
                    if let Some(pl) = PTYS.get_existing(ent_aux) {
                        let p = pl.lock();
                        if p.s2m_len > 0 {
                            pfd.revents |= pfd.events & POLLIN;
                        }
                        if p.m2s_len < PTY_BUF_SIZE {
                            pfd.revents |= pfd.events & POLLOUT;
                        }
                        if pfd.revents == 0 {
                            need_global_poll = true;
                        }
                    } else {
                        pfd.revents = POLLNVAL;
                    }
                }
                FdKind::PtySlave => {
                    if let Some(pl) = PTYS.get_existing(ent_aux) {
                        let p = pl.lock();
                        if p.m2s_len > 0 {
                            pfd.revents |= pfd.events & POLLIN;
                        }
                        if p.s2m_len < PTY_BUF_SIZE {
                            pfd.revents |= pfd.events & POLLOUT;
                        }
                        if pfd.revents == 0 {
                            need_global_poll = true;
                        }
                    } else {
                        pfd.revents = POLLNVAL;
                    }
                }
                FdKind::Dir | FdKind::MemFd => {
                    pfd.revents = pfd.events & (POLLIN | POLLOUT);
                }
                FdKind::UnixSock => {
                    let sid = ent_aux;
                    let peer_id = if let Some(sl) = UNIX_SOCKS.get_existing(sid) {
                        let mut sk = sl.lock();
                        if !sk.used {
                            pfd.revents = POLLNVAL;
                            None
                        } else {
                            match sk.state {
                                UnixSockState::Listening => {
                                    if sk.accept_len > 0 {
                                        pfd.revents |= pfd.events & POLLIN;
                                    } else {
                                        sk.waiters.add(tid);
                                    }
                                    None
                                }
                                UnixSockState::Connected => {
                                    if sk.rx_len > 0 || sk.passed_len > 0 || sk.peer_closed {
                                        pfd.revents |= pfd.events & POLLIN;
                                    } else {
                                        sk.waiters.add(tid);
                                    }
                                    if sk.peer_closed {
                                        pfd.revents |= POLLHUP;
                                        None
                                    } else {
                                        Some(sk.peer)
                                    }
                                }
                                _ => None,
                            }
                        }
                    } else {
                        pfd.revents = POLLNVAL;
                        None
                    };
                    if let Some(pid) = peer_id {
                        if let Some(pl) = UNIX_SOCKS.get_existing(pid) {
                            let mut peer_sk = pl.lock();
                            if peer_sk.rx_len < UNIX_BUF_SIZE {
                                pfd.revents |= pfd.events & POLLOUT;
                            } else if (pfd.events & POLLOUT) != 0 {
                                peer_sk.waiters.add(tid);
                            }
                        }
                    }
                }
            }
            if pfd.revents != 0 {
                ready += 1;
            }
            pfds[i] = pfd;
        }
        let pfds_bytes = unsafe {
            core::slice::from_raw_parts(pfds.as_ptr() as *const u8, total_bytes)
        };
        if !copy_bytes_to_user(fds_ptr, pfds_bytes) {
            unregister_poll_targets(tid, ents);
            break -EFAULT;
        }

        if ready > 0 || timeout_ms == 0 {
            unregister_poll_targets(tid, ents);
            break ready;
        }
        let now = unsafe { sched_get_total_ticks() };
        if timeout_ms >= 0 && now.saturating_sub(start_ticks) >= wait_ticks {
            unregister_poll_targets(tid, ents);
            break 0;
        }
        if !need_global_poll {
            set_poll_waiter(tid, false);
        }
        if timeout_ms < 0 {
            unsafe { sched_block_current() };
        } else {
            unsafe { sched_block_current_until(start_ticks + wait_ticks) };
        }
    };

    dyn_pfds.free_mem();
    dyn_ents.free_mem();
    ret
}

pub(in crate::posix) fn sys_posix_eventfd(initval: u64, flags: u64) -> i64 {
    let tid = current_tid();
    let eid = match EVENTFDS.alloc_slot(
        |e| e.used,
        |e| {
            *e = EventFdState {
                used: true,
                refs: 1,
                counter: initval,
                semaphore: (flags & EFD_SEMAPHORE) != 0,
            };
        },
    ) {
        Some(i) => i,
        None => return -EMFILE,
    };

    let mut ent = FdEntry::empty();
    ent.kind = FdKind::EventFd;
    ent.flags = if (flags & O_NONBLOCK) != 0 { O_NONBLOCK } else { 0 };
    ent.fd_flags = if (flags & O_CLOEXEC) != 0 { FD_CLOEXEC } else { 0 };
    ent.aux_id = eid;

    let Some(tlock) = TASKS.get_or_alloc(tid) else {
        release_fd_entry(ent);
        return -ENOMEM;
    };
    let mut t = tlock.lock();
    ensure_task_init(&mut t, tid);
    let Some(fd) = alloc_fd_in_task(&mut t, 3) else {
        drop(t);
        release_fd_entry(ent);
        return -EMFILE;
    };
    if let Some(slot) = t.fd_get_mut(fd) {
        *slot = ent;
    }
    fd as i64
}
