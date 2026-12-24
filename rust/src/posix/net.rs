use core::mem::size_of;
use crate::ffi::{sched_block_current, sched_prepare_block_current};
use crate::sync::IrqSpinlockGuard;
use super::arena::{WAITQ_INLINE_CAP, set_poll_waiter, wake_poll_waiters, wake_waitqueue_batch};
use super::constants::*;
use super::fs::{alloc_fd_in_task, close_fd_in_task, release_fd_entry, retain_fd_entry};
use super::types::*;
use super::uaccess::*;
use super::{current_tid, ensure_task_init};

fn lock_two_socks<'a>(
    a: usize,
    b: usize,
) -> Option<(IrqSpinlockGuard<'static, UnixSock>, IrqSpinlockGuard<'static, UnixSock>)> {
    if a == b {
        return None;
    }
    let la = UNIX_SOCKS.get_existing(a)?;
    let lb = UNIX_SOCKS.get_existing(b)?;
    if a < b {
        let ga = la.lock();
        let gb = lb.lock();
        Some((ga, gb))
    } else {
        let gb = lb.lock();
        let ga = la.lock();
        Some((ga, gb))
    }
}

pub(in crate::posix) fn read_unix_addr(addr_ptr: u64, addrlen: u64) -> Result<([u8; 108], usize), i64> {
    if addrlen < 2 || addrlen > size_of::<SockAddrUn>() as u64 {
        return Err(-EINVAL);
    }
    let mut raw_buf = [0u8; size_of::<SockAddrUn>()];
    let raw = &mut raw_buf[..addrlen as usize];
    if !crate::uaccess::copy_bytes_from_user(addr_ptr, raw) {
        return Err(-EFAULT);
    }
    let fam = u16::from_le_bytes([raw[0], raw[1]]);
    if fam as u64 != AF_UNIX {
        return Err(-EAFNOSUPPORT);
    }
    let path_bytes = &raw[2..];
    if path_bytes.is_empty() {
        return Err(-EINVAL);
    }
    let mut out = [0u8; 108];
    let len = if path_bytes[0] == 0 {
        path_bytes.len().min(108)
    } else {
        let nul = path_bytes.iter().position(|&b| b == 0).unwrap_or(path_bytes.len());
        if nul == 0 {
            return Err(-EINVAL);
        }
        nul.min(108)
    };
    out[..len].copy_from_slice(&path_bytes[..len]);
    Ok((out, len))
}

pub(in crate::posix) fn sys_unix_socket(domain: u64, stype: u64, _proto: u64) -> i64 {
    if domain != AF_UNIX {
        return -EAFNOSUPPORT;
    }
    let base_type = stype & 0xF;
    if base_type != SOCK_STREAM && base_type != 2 && base_type != 5 {
        return -EOPNOTSUPP;
    }
    let tid = current_tid();
    let sid = {
        let _alloc = UNIX_ALLOC_LOCK.lock();
        match UNIX_SOCKS.alloc_slot(|s| s.used, |s| s.reset_active()) {
            Some(i) => i,
            None => return -EMFILE,
        }
    };

    let mut ent = FdEntry::empty();
    ent.kind = FdKind::UnixSock;
    ent.flags = if (stype & SOCK_NONBLOCK) != 0 { O_NONBLOCK } else { 0 };
    ent.fd_flags = if (stype & SOCK_CLOEXEC) != 0 { FD_CLOEXEC } else { 0 };
    ent.aux_id = sid;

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

pub(in crate::posix) fn sys_unix_socketpair(domain: u64, stype: u64, _proto: u64, sv_ptr: u64) -> i64 {
    if domain != AF_UNIX {
        return -EAFNOSUPPORT;
    }
    let tid = current_tid();
    let (id0, id1) = {
        let _alloc = UNIX_ALLOC_LOCK.lock();
        let Some(id0) = UNIX_SOCKS.alloc_slot(|s| s.used, |s| s.reset_active()) else {
            return -EMFILE;
        };
        let Some(id1) = UNIX_SOCKS.alloc_slot(|s| s.used, |s| s.reset_active()) else {
            if let Some(l0) = UNIX_SOCKS.get_existing(id0) {
                *l0.lock() = UnixSock::empty();
            }
            return -EMFILE;
        };
        if let Some((mut g0, mut g1)) = lock_two_socks(id0, id1) {
            g0.state = UnixSockState::Connected;
            g1.state = UnixSockState::Connected;
            g0.peer = id1;
            g1.peer = id0;
        }
        (id0, id1)
    };

    let flags = if (stype & SOCK_NONBLOCK) != 0 { O_NONBLOCK } else { 0 };
    let fd_flags = if (stype & SOCK_CLOEXEC) != 0 { FD_CLOEXEC } else { 0 };

    let mut ent0 = FdEntry::empty();
    ent0.kind = FdKind::UnixSock;
    ent0.flags = flags;
    ent0.fd_flags = fd_flags;
    ent0.aux_id = id0;

    let mut ent1 = FdEntry::empty();
    ent1.kind = FdKind::UnixSock;
    ent1.flags = flags;
    ent1.fd_flags = fd_flags;
    ent1.aux_id = id1;

    let (fd0, fd1) = {
        let Some(tlock) = TASKS.get_or_alloc(tid) else {
            release_fd_entry(ent0);
            release_fd_entry(ent1);
            return -ENOMEM;
        };
        let mut t = tlock.lock();
        ensure_task_init(&mut t, tid);
        let Some(fd0) = alloc_fd_in_task(&mut t, 3) else {
            drop(t);
            release_fd_entry(ent0);
            release_fd_entry(ent1);
            return -EMFILE;
        };
        if let Some(s) = t.fd_get_mut(fd0) {
            *s = ent0;
        }
        let Some(fd1) = alloc_fd_in_task(&mut t, fd0 + 1) else {
            if let Some(s) = t.fd_get_mut(fd0) {
                *s = FdEntry::empty();
            }
            drop(t);
            release_fd_entry(ent0);
            release_fd_entry(ent1);
            return -EMFILE;
        };
        if let Some(s) = t.fd_get_mut(fd1) {
            *s = ent1;
        }
        (fd0, fd1)
    };

    let pair = [fd0 as i32, fd1 as i32];
    if !write_user(sv_ptr, &pair) {
        let _ = close_fd_in_task(tid, fd0);
        let _ = close_fd_in_task(tid, fd1);
        return -EFAULT;
    }
    0
}

pub(in crate::posix) fn sys_unix_bind(fd: i64, addr_ptr: u64, addrlen: u64) -> i64 {
    if fd < 0 {
        return -EBADF;
    }
    let (path, plen) = match read_unix_addr(addr_ptr, addrlen) {
        Ok(v) => v,
        Err(e) => return e,
    };
    let tid = current_tid();
    let ent = {
        let Some(tlock) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
        let mut t = tlock.lock();
        ensure_task_init(&mut t, tid);
        t.fd_get(fd as usize).unwrap_or(FdEntry::empty())
    };
    if ent.kind != FdKind::UnixSock {
        return -ENOTSOCK;
    }
    let sid = ent.aux_id;

    let _alloc = UNIX_ALLOC_LOCK.lock();
    let Some(slock) = UNIX_SOCKS.get_existing(sid) else { return -ENOTSOCK; };
    {
        let sk = slock.lock();
        if !sk.used || sk.state != UnixSockState::Unbound {
            return -EINVAL;
        }
    }
    let n = UNIX_SOCKS.allocated_len();
    for i in 0..n {
        if i == sid {
            continue;
        }
        if let Some(other) = UNIX_SOCKS.get_existing(i) {
            let sk = other.lock();
            if sk.used
                && (sk.state == UnixSockState::Bound || sk.state == UnixSockState::Listening)
                && sk.sun_path_len == plen
                && sk.sun_path[..plen] == path[..plen]
            {
                return -EADDRINUSE;
            }
        }
    }
    let mut sk = slock.lock();
    sk.sun_path = path;
    sk.sun_path_len = plen;
    sk.state = UnixSockState::Bound;
    0
}

pub(in crate::posix) fn sys_unix_listen(fd: i64, _backlog: i32) -> i64 {
    if fd < 0 {
        return -EBADF;
    }
    let tid = current_tid();
    let ent = {
        let Some(tlock) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
        let mut t = tlock.lock();
        ensure_task_init(&mut t, tid);
        t.fd_get(fd as usize).unwrap_or(FdEntry::empty())
    };
    if ent.kind != FdKind::UnixSock {
        return -ENOTSOCK;
    }
    let Some(slock) = UNIX_SOCKS.get_existing(ent.aux_id) else { return -ENOTSOCK; };
    let mut sk = slock.lock();
    if !sk.used || (sk.state != UnixSockState::Bound && sk.state != UnixSockState::Listening) {
        return -EINVAL;
    }
    sk.state = UnixSockState::Listening;
    0
}

pub(in crate::posix) fn sys_unix_connect(fd: i64, addr_ptr: u64, addrlen: u64) -> i64 {
    if fd < 0 {
        return -EBADF;
    }
    let (path, plen) = match read_unix_addr(addr_ptr, addrlen) {
        Ok(v) => v,
        Err(e) => return e,
    };
    let tid = current_tid();
    let ent = {
        let Some(tlock) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
        let mut t = tlock.lock();
        ensure_task_init(&mut t, tid);
        t.fd_get(fd as usize).unwrap_or(FdEntry::empty())
    };
    if ent.kind != FdKind::UnixSock {
        return -ENOTSOCK;
    }
    let cid = ent.aux_id;

    let _alloc = UNIX_ALLOC_LOCK.lock();
    let Some(clock) = UNIX_SOCKS.get_existing(cid) else { return -ENOTSOCK; };
    {
        let csk = clock.lock();
        if !csk.used {
            return -EBADF;
        }
        if csk.state == UnixSockState::Connected {
            return -EISCONN;
        }
    }

    let mut listener = None;
    let n = UNIX_SOCKS.allocated_len();
    for i in 0..n {
        if let Some(l) = UNIX_SOCKS.get_existing(i) {
            let sk = l.lock();
            if sk.used
                && sk.state == UnixSockState::Listening
                && sk.sun_path_len == plen
                && sk.sun_path[..plen] == path[..plen]
            {
                listener = Some(i);
                break;
            }
        }
    }
    let Some(lid) = listener else { return -ECONNREFUSED; };
    let Some(llock) = UNIX_SOCKS.get_existing(lid) else { return -ECONNREFUSED; };
    {
        let lsk = llock.lock();
        if lsk.accept_len >= UNIX_MAX_PENDING {
            return -EAGAIN;
        }
    }

    let Some(sid) = UNIX_SOCKS.alloc_slot(|s| s.used, |s| s.reset_active()) else {
        return -ENOMEM;
    };
    if let Some((mut ssk, mut csk)) = lock_two_socks(sid, cid) {
        ssk.state = UnixSockState::Connected;
        ssk.peer = cid;
        csk.state = UnixSockState::Connected;
        csk.peer = sid;
        csk.peer_closed = false;
    }
    {
        let mut lsk = llock.lock();
        if lsk.accept_len < UNIX_MAX_PENDING {
            let qidx = lsk.accept_len;
            lsk.accept_queue[qidx] = sid;
            lsk.accept_len += 1;
        }
    }
    wake_poll_waiters();
    0
}

pub(in crate::posix) fn sys_unix_accept(fd: i64, addr_ptr: u64, addrlen_ptr: u64, flags: u64) -> i64 {
    if fd < 0 {
        return -EBADF;
    }
    let tid = current_tid();
    let ent = {
        let Some(tlock) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
        let mut t = tlock.lock();
        ensure_task_init(&mut t, tid);
        t.fd_get(fd as usize).unwrap_or(FdEntry::empty())
    };
    if ent.kind != FdKind::UnixSock {
        return -ENOTSOCK;
    }
    let lid = ent.aux_id;
    let nonblock = (ent.flags & O_NONBLOCK) != 0;

    loop {
        set_poll_waiter(tid, true);
        unsafe { sched_prepare_block_current() };
        let popped = {
            let Some(llock) = UNIX_SOCKS.get_existing(lid) else { set_poll_waiter(tid, false); return -EINVAL; };
            let mut lsk = llock.lock();
            if !lsk.used || lsk.state != UnixSockState::Listening {
                set_poll_waiter(tid, false);
                return -EINVAL;
            }
            if lsk.accept_len > 0 {
                let sid = lsk.accept_queue[0];
                let qlen = lsk.accept_len;
                for i in 1..qlen {
                    lsk.accept_queue[i - 1] = lsk.accept_queue[i];
                }
                lsk.accept_len -= 1;
                Some(sid)
            } else {
                None
            }
        };

        if let Some(sid) = popped {
            set_poll_waiter(tid, false);
            let mut new_ent = FdEntry::empty();
            new_ent.kind = FdKind::UnixSock;
            new_ent.flags = if (flags & SOCK_NONBLOCK) != 0 { O_NONBLOCK } else { 0 };
            new_ent.fd_flags = if (flags & SOCK_CLOEXEC) != 0 { FD_CLOEXEC } else { 0 };
            new_ent.aux_id = sid;

            let Some(tlock) = TASKS.get_or_alloc(tid) else {
                release_fd_entry(new_ent);
                return -ENOMEM;
            };
            let mut t = tlock.lock();
            ensure_task_init(&mut t, tid);
            let Some(nfd) = alloc_fd_in_task(&mut t, 3) else {
                drop(t);
                release_fd_entry(new_ent);
                return -EMFILE;
            };
            if let Some(slot) = t.fd_get_mut(nfd) {
                *slot = new_ent;
            }
            drop(t);

            if addr_ptr != 0 && addrlen_ptr != 0 {
                let zero_len: u32 = 2;
                let fam: u16 = AF_UNIX as u16;
                let _ = write_user(addr_ptr, &fam);
                let _ = write_user(addrlen_ptr, &zero_len);
            }
            return nfd as i64;
        }

        if nonblock {
            set_poll_waiter(tid, false);
            return -EAGAIN;
        }
        unsafe { sched_block_current() };
    }
}

pub(in crate::posix) fn sys_unix_shutdown(fd: i64, how: i32) -> i64 {
    if fd < 0 {
        return -EBADF;
    }
    let tid = current_tid();
    let ent = {
        let Some(tlock) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
        let mut t = tlock.lock();
        ensure_task_init(&mut t, tid);
        t.fd_get(fd as usize).unwrap_or(FdEntry::empty())
    };
    if ent.kind != FdKind::UnixSock {
        return -ENOTSOCK;
    }
    let sid = ent.aux_id;
    let peer_to_notify = {
        let Some(slock) = UNIX_SOCKS.get_existing(sid) else { return -ENOTSOCK; };
        let mut sk = slock.lock();
        if !sk.used {
            return -ENOTSOCK;
        }
        if how == 0 || how == 2 {
            sk.shut_rd = true;
        }
        if how == 1 || how == 2 {
            sk.shut_wr = true;
            if sk.peer != usize::MAX {
                Some(sk.peer)
            } else {
                None
            }
        } else {
            None
        }
    };
    if let Some(peer) = peer_to_notify {
        let mut wq_buf = [0i32; WAITQ_INLINE_CAP];
        let mut wq_len = 0usize;
        let mut wq_ov = false;
        if let Some(plock) = UNIX_SOCKS.get_existing(peer) {
            let mut psk = plock.lock();
            if psk.used {
                psk.peer_closed = true;
                (wq_len, wq_ov) = psk.waiters.drain(&mut wq_buf);
            }
        }
        wake_waitqueue_batch(&wq_buf[..wq_len], wq_ov);
    }
    0
}

pub(in crate::posix) fn unix_sock_send_bytes(sid: usize, nonblock: bool, src: &[u8], tid: usize) -> i64 {
    let mut written = 0usize;
    while written < src.len() {
        unsafe { sched_prepare_block_current() };
        let peer = {
            let Some(slock) = UNIX_SOCKS.get_existing(sid) else { return -EBADF; };
            let sk = slock.lock();
            if !sk.used || sk.state != UnixSockState::Connected {
                return if written > 0 { written as i64 } else { -ENOTCONN };
            }
            if sk.shut_wr || sk.peer_closed {
                return if written > 0 { written as i64 } else { -EPIPE };
            }
            sk.peer
        };

        let Some((sk, mut psk)) = lock_two_socks(sid, peer) else {
            return if written > 0 { written as i64 } else { -EPIPE };
        };
        if !sk.used || sk.state != UnixSockState::Connected {
            return if written > 0 { written as i64 } else { -ENOTCONN };
        }
        if sk.shut_wr || sk.peer_closed || !psk.used {
            return if written > 0 { written as i64 } else { -EPIPE };
        }
        let before = written;
        while written < src.len() && psk.push_rx(src[written]) {
            written += 1;
        }
        let mut wq_buf = [0i32; WAITQ_INLINE_CAP];
        let (wq_len, wq_ov) = if written > before {
            psk.waiters.drain(&mut wq_buf)
        } else {
            (0, false)
        };
        let done = written == src.len() || nonblock;
        if done {
            psk.waiters.remove(tid);
        } else {
            psk.waiters.add(tid);
        }
        drop(psk);
        drop(sk);

        if wq_len > 0 || wq_ov {
            wake_waitqueue_batch(&wq_buf[..wq_len], wq_ov);
        }
        if done {
            return if written > 0 { written as i64 } else { -EAGAIN };
        }
        unsafe { sched_block_current() };
    }
    written as i64
}

pub(in crate::posix) fn unix_sock_recv_bytes(sid: usize, nonblock: bool, dst: &mut [u8], tid: usize) -> i64 {
    loop {
        unsafe { sched_prepare_block_current() };
        let mut wq_buf = [0i32; WAITQ_INLINE_CAP];
        let res = {
            let Some(slock) = UNIX_SOCKS.get_existing(sid) else { return -EBADF; };
            let mut sk = slock.lock();
            if !sk.used || sk.state != UnixSockState::Connected {
                return -ENOTCONN;
            }
            if sk.rx_len > 0 {
                let mut n = 0usize;
                while n < dst.len() {
                    let Some(b) = sk.pop_rx() else { break };
                    dst[n] = b;
                    n += 1;
                }
                sk.waiters.remove(tid);
                let (wq_n, ov) = sk.waiters.drain(&mut wq_buf);
                Some((n as i64, wq_n, ov))
            } else if sk.peer_closed || sk.shut_rd {
                sk.waiters.remove(tid);
                return 0;
            } else if nonblock {
                sk.waiters.remove(tid);
                return -EAGAIN;
            } else {
                sk.waiters.add(tid);
                None
            }
        };

        if let Some((n, wq_n, ov)) = res {
            if wq_n > 0 || ov {
                wake_waitqueue_batch(&wq_buf[..wq_n], ov);
            }
            return n;
        }
        unsafe { sched_block_current() };
    }
}

pub(in crate::posix) fn sys_unix_sendmsg(fd: i64, msg_ptr: u64, flags: u64) -> i64 {
    if fd < 0 {
        return -EBADF;
    }
    let Some(msg) = read_user::<LinuxMsgHdr>(msg_ptr) else { return -EFAULT; };
    let tid = current_tid();
    let ent = {
        let Some(tlock) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
        let mut t = tlock.lock();
        ensure_task_init(&mut t, tid);
        t.fd_get(fd as usize).unwrap_or(FdEntry::empty())
    };
    if ent.kind != FdKind::UnixSock {
        return -ENOTSOCK;
    }
    let sid = ent.aux_id;
    let nonblock = (ent.flags & O_NONBLOCK) != 0 || (flags & 0x40) != 0;

    let mut pass_entries: [FdEntry; UNIX_MAX_PASS_FDS] = [FdEntry::empty(); UNIX_MAX_PASS_FDS];
    let mut pass_cnt = 0usize;
    if msg.msg_control != 0 && msg.msg_controllen >= size_of::<LinuxCMsgHdr>() as u64 {
        let mut off = 0u64;
        while off + size_of::<LinuxCMsgHdr>() as u64 <= msg.msg_controllen {
            let Some(ch) = read_user::<LinuxCMsgHdr>(msg.msg_control + off) else { return -EFAULT; };
            if ch.cmsg_len < size_of::<LinuxCMsgHdr>() as u64 || off + ch.cmsg_len > msg.msg_controllen {
                break;
            }
            if ch.cmsg_level == SOL_SOCKET && ch.cmsg_type == SCM_RIGHTS {
                let data_off = off + size_of::<LinuxCMsgHdr>() as u64;
                let data_len = (ch.cmsg_len - size_of::<LinuxCMsgHdr>() as u64) as usize;
                let nfds = data_len / 4;
                let Some(tlock) = TASKS.get_existing(tid) else { return -EBADF; };
                let t = tlock.lock();
                for i in 0..nfds {
                    if pass_cnt >= UNIX_MAX_PASS_FDS {
                        break;
                    }
                    let Some(pfd) = read_user::<i32>(msg.msg_control + data_off + (i * 4) as u64) else {
                        return -EFAULT;
                    };
                    if pfd < 0 {
                        return -EBADF;
                    }
                    let Some(fent) = t.fd_get(pfd as usize) else { return -EBADF; };
                    if fent.kind == FdKind::Empty {
                        return -EBADF;
                    }
                    pass_entries[pass_cnt] = fent;
                    pass_cnt += 1;
                }
            }
            let step = (ch.cmsg_len + 7) & !7;
            if step == 0 {
                break;
            }
            off += step;
        }
    }

    if pass_cnt > 0 {
        let peer = {
            let Some(slock) = UNIX_SOCKS.get_existing(sid) else { return -ENOTCONN; };
            let sk = slock.lock();
            if !sk.used || sk.state != UnixSockState::Connected {
                return -ENOTCONN;
            }
            if sk.peer_closed {
                return -EPIPE;
            }
            sk.peer
        };
        let Some((sk, psk)) = lock_two_socks(sid, peer) else { return -EPIPE; };
        if !sk.used || sk.state != UnixSockState::Connected {
            return -ENOTCONN;
        }
        if !psk.used || sk.peer_closed {
            return -EPIPE;
        }
        if psk.passed_len + pass_cnt > UNIX_MAX_PASS_FDS {
            return -EAGAIN;
        }
        drop(psk);
        drop(sk);

        // Retain FDs (acquires resource locks without holding socket locks)
        for i in 0..pass_cnt {
            retain_fd_entry(&pass_entries[i]);
        }

        let Some((_, mut psk)) = lock_two_socks(sid, peer) else {
            for i in 0..pass_cnt {
                release_fd_entry(pass_entries[i]);
            }
            return -EPIPE;
        };
        if psk.passed_len + pass_cnt > UNIX_MAX_PASS_FDS {
            drop(psk);
            for i in 0..pass_cnt {
                release_fd_entry(pass_entries[i]);
            }
            return -EAGAIN;
        }
        for i in 0..pass_cnt {
            let idx = psk.passed_len;
            psk.passed_fds[idx] = pass_entries[i];
            psk.passed_len += 1;
        }
        drop(psk);
        wake_poll_waiters();
    }

    let mut total = 0i64;
    for i in 0..msg.msg_iovlen {
        let Some(iov) = read_user::<IoVec>(msg.msg_iov + i * size_of::<IoVec>() as u64) else {
            return -EFAULT;
        };
        if iov.iov_len == 0 {
            continue;
        }
        let Some(w) = copy_user_bytes_in(iov.iov_base, iov.iov_len, |src| {
            unix_sock_send_bytes(sid, nonblock || total > 0, src, tid)
        }) else {
            return -EFAULT;
        };
        if w < 0 {
            return if total > 0 { total } else { w };
        }
        total += w;
        if (w as u64) < iov.iov_len {
            break;
        }
    }
    total
}

pub(in crate::posix) fn sys_unix_recvmsg(fd: i64, msg_ptr: u64, flags: u64) -> i64 {
    if fd < 0 {
        return -EBADF;
    }
    let Some(mut msg) = read_user::<LinuxMsgHdr>(msg_ptr) else { return -EFAULT; };
    let tid = current_tid();
    let ent = {
        let Some(tlock) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
        let mut t = tlock.lock();
        ensure_task_init(&mut t, tid);
        t.fd_get(fd as usize).unwrap_or(FdEntry::empty())
    };
    if ent.kind != FdKind::UnixSock {
        return -ENOTSOCK;
    }
    let sid = ent.aux_id;
    let nonblock = (ent.flags & O_NONBLOCK) != 0 || (flags & 0x40) != 0;

    let mut total = 0i64;
    for i in 0..msg.msg_iovlen {
        let Some(iov) = read_user::<IoVec>(msg.msg_iov + i * size_of::<IoVec>() as u64) else {
            return -EFAULT;
        };
        if iov.iov_len == 0 {
            continue;
        }
        let Ok(iov_len) = usize::try_from(iov.iov_len) else {
            return -EFAULT;
        };
        if !user_range_writable(iov.iov_base, iov.iov_len) {
            return -EFAULT;
        }
        let r = if iov_len <= USER_BOUNCE_STACK_LEN {
            let mut sbuf = [0u8; USER_BOUNCE_STACK_LEN];
            let r = unix_sock_recv_bytes(sid, nonblock || total > 0, &mut sbuf[..iov_len], tid);
            if r > 0 && !copy_bytes_to_user(iov.iov_base, &sbuf[..(r as usize).min(iov_len)]) {
                return -EFAULT;
            }
            r
        } else {
            let Some(mut kbuf) = KernelBuf::new_zeroed(iov_len) else {
                return -ENOMEM;
            };
            let r = unix_sock_recv_bytes(sid, nonblock || total > 0, kbuf.as_mut_slice(), tid);
            if r > 0 && !copy_bytes_to_user(iov.iov_base, &kbuf.as_slice()[..(r as usize).min(iov_len)]) {
                return -EFAULT;
            }
            r
        };
        if r < 0 {
            return if total > 0 { total } else { r };
        }
        total += r;
        if (r as u64) < iov.iov_len {
            break;
        }
    }

    let mut ctrl_written = 0u64;
    if msg.msg_control != 0 && msg.msg_controllen >= size_of::<LinuxCMsgHdr>() as u64 {
        let max_fit = ((msg.msg_controllen as usize) - size_of::<LinuxCMsgHdr>()) / 4;
        let mut taken = [FdEntry::empty(); UNIX_MAX_PASS_FDS];
        let mut take = 0usize;

        if let Some(slock) = UNIX_SOCKS.get_existing(sid) {
            let mut sk = slock.lock();
            let avail_fds = sk.passed_len;
            if avail_fds > 0 {
                take = avail_fds.min(max_fit).min(UNIX_MAX_PASS_FDS);
                for i in 0..take {
                    taken[i] = sk.passed_fds[i];
                }
                for i in take..avail_fds {
                    sk.passed_fds[i - take] = sk.passed_fds[i];
                }
                sk.passed_len -= take;
            }
        }

        if take > 0 {
            let cmsg_len = size_of::<LinuxCMsgHdr>() + take * 4;
            let ch = LinuxCMsgHdr {
                cmsg_len: cmsg_len as u64,
                cmsg_level: SOL_SOCKET,
                cmsg_type: SCM_RIGHTS,
            };
            if !write_user(msg.msg_control, &ch) {
                for i in 0..take {
                    release_fd_entry(taken[i]);
                }
                return -EFAULT;
            }
            let data_base = msg.msg_control + size_of::<LinuxCMsgHdr>() as u64;
            for i in 0..take {
                let fent = taken[i];
                let new_fd = if let Some(tlock) = TASKS.get_or_alloc(tid) {
                    let mut t = tlock.lock();
                    if let Some(nfd) = alloc_fd_in_task(&mut t, 3) {
                        let mut stored = fent;
                        stored.fd_flags = if (flags & 0x40000000) != 0 { FD_CLOEXEC } else { 0 };
                        if let Some(slot) = t.fd_get_mut(nfd) {
                            *slot = stored;
                        }
                        nfd as i32
                    } else {
                        drop(t);
                        release_fd_entry(fent);
                        -1
                    }
                } else {
                    release_fd_entry(fent);
                    -1
                };
                let _ = write_user(data_base + (i * 4) as u64, &new_fd);
            }
            ctrl_written = ((cmsg_len + 7) & !7) as u64;
            if ctrl_written > msg.msg_controllen {
                ctrl_written = cmsg_len as u64;
            }
        }
    }
    msg.msg_controllen = ctrl_written;
    msg.msg_flags = 0;
    let _ = write_user(msg_ptr, &msg);
    total
}
