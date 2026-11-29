use core::mem::size_of;
use crate::ffi::{sched_block_current, sched_prepare_block_current};
use super::constants::*;
use super::types::*;
use super::uaccess::*;
use super::fs::{alloc_fd_in_task, close_fd_locked, release_fd_entry_locked, retain_fd_entry_locked};
use super::ipc::wake_poll_waiters_locked;
use super::{current_tid, ensure_task_init};

pub(in crate::posix) fn read_unix_addr(addr_ptr: u64, addrlen: u64) -> Result<([u8; 108], usize), i64> {
    if addrlen < 2 || addrlen > size_of::<SockAddrUn>() as u64 {
        return Err(-EINVAL);
    }
    let Some(raw) = user_slice(addr_ptr, addrlen) else {
        return Err(-EFAULT);
    };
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
        // abstract socket
        path_bytes.len().min(108)
    } else {
        let nul = path_bytes.iter().position(|&b| b == 0).unwrap_or(path_bytes.len());
        if nul == 0 { return Err(-EINVAL); }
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
    let mut tbl = POSIX_LOCK.lock();
    ensure_task_init(&mut tbl.tasks[tid], tid);
    let mut slot = None;
    for i in 0..MAX_UNIX_SOCKS {
        if !tbl.socks[i].used {
            tbl.socks[i].reset_active();
            slot = Some(i);
            break;
        }
    }
    let Some(sid) = slot else { return -EMFILE; };
    let Some(fd) = alloc_fd_in_task(&mut tbl.tasks[tid], 3) else {
        tbl.socks[sid] = UnixSock::empty();
        return -EMFILE;
    };
    tbl.tasks[tid].fds[fd] = FdEntry {
        kind: FdKind::UnixSock,
        flags: if (stype & SOCK_NONBLOCK) != 0 { O_NONBLOCK } else { 0 },
        fd_flags: if (stype & SOCK_CLOEXEC) != 0 { FD_CLOEXEC } else { 0 },
        offset: 0,
        aux_id: sid,
        path_len: 0,
        path: [0; MAX_PATH],
    };
    fd as i64
}

pub(in crate::posix) fn sys_unix_socketpair(domain: u64, stype: u64, _proto: u64, sv_ptr: u64) -> i64 {
    if domain != AF_UNIX {
        return -EAFNOSUPPORT;
    }
    let tid = current_tid();
    let mut tbl = POSIX_LOCK.lock();
    ensure_task_init(&mut tbl.tasks[tid], tid);
    let mut s0 = None;
    let mut s1 = None;
    for i in 0..MAX_UNIX_SOCKS {
        if !tbl.socks[i].used {
            if s0.is_none() { s0 = Some(i); }
            else { s1 = Some(i); break; }
        }
    }
    let (Some(id0), Some(id1)) = (s0, s1) else { return -EMFILE; };
    tbl.socks[id0].reset_active();
    tbl.socks[id1].reset_active();
    tbl.socks[id0].state = UnixSockState::Connected;
    tbl.socks[id1].state = UnixSockState::Connected;
    tbl.socks[id0].peer = id1;
    tbl.socks[id1].peer = id0;

    let Some(fd0) = alloc_fd_in_task(&mut tbl.tasks[tid], 3) else {
        tbl.socks[id0] = UnixSock::empty();
        tbl.socks[id1] = UnixSock::empty();
        return -EMFILE;
    };
    let flags = if (stype & SOCK_NONBLOCK) != 0 { O_NONBLOCK } else { 0 };
    let fd_flags = if (stype & SOCK_CLOEXEC) != 0 { FD_CLOEXEC } else { 0 };
    tbl.tasks[tid].fds[fd0] = FdEntry {
        kind: FdKind::UnixSock, flags, fd_flags, offset: 0, aux_id: id0, path_len: 0, path: [0; MAX_PATH],
    };
    let Some(fd1) = alloc_fd_in_task(&mut tbl.tasks[tid], 3) else {
        tbl.tasks[tid].fds[fd0] = FdEntry::empty();
        tbl.socks[id0] = UnixSock::empty();
        tbl.socks[id1] = UnixSock::empty();
        return -EMFILE;
    };
    tbl.tasks[tid].fds[fd1] = FdEntry {
        kind: FdKind::UnixSock, flags, fd_flags, offset: 0, aux_id: id1, path_len: 0, path: [0; MAX_PATH],
    };
    let pair = [fd0 as i32, fd1 as i32];
    if !write_user(sv_ptr, &pair) {
        let _ = close_fd_locked(&mut tbl, tid, fd0);
        let _ = close_fd_locked(&mut tbl, tid, fd1);
        return -EFAULT;
    }
    0
}

pub(in crate::posix) fn sys_unix_bind(fd: i64, addr_ptr: u64, addrlen: u64) -> i64 {
    if fd < 0 || (fd as usize) >= MAX_FDS { return -EBADF; }
    let (path, plen) = match read_unix_addr(addr_ptr, addrlen) {
        Ok(v) => v,
        Err(e) => return e,
    };
    let tid = current_tid();
    let mut tbl = POSIX_LOCK.lock();
    ensure_task_init(&mut tbl.tasks[tid], tid);
    let ent = tbl.tasks[tid].fds[fd as usize];
    if ent.kind != FdKind::UnixSock || ent.aux_id >= MAX_UNIX_SOCKS { return -ENOTSOCK; }
    let sid = ent.aux_id;
    if tbl.socks[sid].state != UnixSockState::Unbound { return -EINVAL; }
    for i in 0..MAX_UNIX_SOCKS {
        let sk = &tbl.socks[i];
        if sk.used && (sk.state == UnixSockState::Bound || sk.state == UnixSockState::Listening)
            && sk.sun_path_len == plen && sk.sun_path[..plen] == path[..plen]
        {
            return -EADDRINUSE;
        }
    }
    tbl.socks[sid].sun_path = path;
    tbl.socks[sid].sun_path_len = plen;
    tbl.socks[sid].state = UnixSockState::Bound;
    0
}

pub(in crate::posix) fn sys_unix_listen(fd: i64, _backlog: i32) -> i64 {
    if fd < 0 || (fd as usize) >= MAX_FDS { return -EBADF; }
    let tid = current_tid();
    let mut tbl = POSIX_LOCK.lock();
    ensure_task_init(&mut tbl.tasks[tid], tid);
    let ent = tbl.tasks[tid].fds[fd as usize];
    if ent.kind != FdKind::UnixSock || ent.aux_id >= MAX_UNIX_SOCKS { return -ENOTSOCK; }
    let sid = ent.aux_id;
    if tbl.socks[sid].state != UnixSockState::Bound && tbl.socks[sid].state != UnixSockState::Listening {
        return -EINVAL;
    }
    tbl.socks[sid].state = UnixSockState::Listening;
    0
}

pub(in crate::posix) fn sys_unix_connect(fd: i64, addr_ptr: u64, addrlen: u64) -> i64 {
    if fd < 0 || (fd as usize) >= MAX_FDS { return -EBADF; }
    let (path, plen) = match read_unix_addr(addr_ptr, addrlen) {
        Ok(v) => v,
        Err(e) => return e,
    };
    let tid = current_tid();
    let mut tbl = POSIX_LOCK.lock();
    ensure_task_init(&mut tbl.tasks[tid], tid);
    let ent = tbl.tasks[tid].fds[fd as usize];
    if ent.kind != FdKind::UnixSock || ent.aux_id >= MAX_UNIX_SOCKS { return -ENOTSOCK; }
    let cid = ent.aux_id;
    if tbl.socks[cid].state == UnixSockState::Connected { return -EISCONN; }

    let mut listener = None;
    for i in 0..MAX_UNIX_SOCKS {
        let sk = &tbl.socks[i];
        if sk.used && sk.state == UnixSockState::Listening
            && sk.sun_path_len == plen && sk.sun_path[..plen] == path[..plen]
        {
            listener = Some(i);
            break;
        }
    }
    let Some(lid) = listener else { return -ECONNREFUSED; };
    if tbl.socks[lid].accept_len >= UNIX_MAX_PENDING { return -EAGAIN; }

    let mut srv = None;
    for i in 0..MAX_UNIX_SOCKS {
        if !tbl.socks[i].used {
            srv = Some(i);
            break;
        }
    }
    let Some(sid) = srv else { return -ENOMEM; };
    tbl.socks[sid].reset_active();
    tbl.socks[sid].state = UnixSockState::Connected;
    tbl.socks[sid].peer = cid;
    tbl.socks[cid].state = UnixSockState::Connected;
    tbl.socks[cid].peer = sid;
    tbl.socks[cid].peer_closed = false;

    let qidx = tbl.socks[lid].accept_len;
    tbl.socks[lid].accept_queue[qidx] = sid;
    tbl.socks[lid].accept_len += 1;
    wake_poll_waiters_locked(&mut tbl);
    0
}

pub(in crate::posix) fn sys_unix_accept(fd: i64, addr_ptr: u64, addrlen_ptr: u64, flags: u64) -> i64 {
    if fd < 0 || (fd as usize) >= MAX_FDS { return -EBADF; }
    let tid = current_tid();
    let ent = {
        let mut tbl = POSIX_LOCK.lock();
        ensure_task_init(&mut tbl.tasks[tid], tid);
        tbl.tasks[tid].fds[fd as usize]
    };
    if ent.kind != FdKind::UnixSock || ent.aux_id >= MAX_UNIX_SOCKS { return -ENOTSOCK; }
    let lid = ent.aux_id;
    let nonblock = (ent.flags & O_NONBLOCK) != 0;

    loop {
        {
            let mut tbl = POSIX_LOCK.lock();
            if !tbl.socks[lid].used || tbl.socks[lid].state != UnixSockState::Listening {
                return -EINVAL;
            }
            if tbl.socks[lid].accept_len > 0 {
                let sid = tbl.socks[lid].accept_queue[0];
                let qlen = tbl.socks[lid].accept_len;
                for i in 1..qlen {
                    tbl.socks[lid].accept_queue[i - 1] = tbl.socks[lid].accept_queue[i];
                }
                tbl.socks[lid].accept_len -= 1;

                let Some(nfd) = alloc_fd_in_task(&mut tbl.tasks[tid], 3) else {
                    release_fd_entry_locked(&mut tbl, FdEntry {
                        kind: FdKind::UnixSock, flags: 0, fd_flags: 0, offset: 0, aux_id: sid, path_len: 0, path: [0; MAX_PATH],
                    });
                    return -EMFILE;
                };
                tbl.tasks[tid].fds[nfd] = FdEntry {
                    kind: FdKind::UnixSock,
                    flags: if (flags & SOCK_NONBLOCK) != 0 { O_NONBLOCK } else { 0 },
                    fd_flags: if (flags & SOCK_CLOEXEC) != 0 { FD_CLOEXEC } else { 0 },
                    offset: 0,
                    aux_id: sid,
                    path_len: 0,
                    path: [0; MAX_PATH],
                };
                if addr_ptr != 0 && addrlen_ptr != 0 {
                    let zero_len: u32 = 2;
                    let fam: u16 = AF_UNIX as u16;
                    let _ = write_user(addr_ptr, &fam);
                    let _ = write_user(addrlen_ptr, &zero_len);
                }
                return nfd as i64;
            }
            if nonblock {
                return -EAGAIN;
            }
            tbl.poll_waiters[tid] = true;
            unsafe { sched_prepare_block_current() };
        }
        unsafe { sched_block_current() };
    }
}

pub(in crate::posix) fn sys_unix_shutdown(fd: i64, how: i32) -> i64 {
    if fd < 0 || (fd as usize) >= MAX_FDS { return -EBADF; }
    let tid = current_tid();
    let mut tbl = POSIX_LOCK.lock();
    ensure_task_init(&mut tbl.tasks[tid], tid);
    let ent = tbl.tasks[tid].fds[fd as usize];
    if ent.kind != FdKind::UnixSock || ent.aux_id >= MAX_UNIX_SOCKS { return -ENOTSOCK; }
    let sid = ent.aux_id;
    if how == 0 || how == 2 { tbl.socks[sid].shut_rd = true; }
    if how == 1 || how == 2 {
        tbl.socks[sid].shut_wr = true;
        let peer = tbl.socks[sid].peer;
        if peer < MAX_UNIX_SOCKS && tbl.socks[peer].used {
            tbl.socks[peer].peer_closed = true;
        }
        wake_poll_waiters_locked(&mut tbl);
    }
    0
}

pub(in crate::posix) fn unix_sock_send_bytes(sid: usize, nonblock: bool, src: &[u8], tid: usize) -> i64 {
    if sid >= MAX_UNIX_SOCKS { return -EBADF; }
    let mut written = 0usize;
    while written < src.len() {
        {
            let mut tbl = POSIX_LOCK.lock();
            if !tbl.socks[sid].used || tbl.socks[sid].state != UnixSockState::Connected {
                return if written > 0 { written as i64 } else { -ENOTCONN };
            }
            if tbl.socks[sid].shut_wr || tbl.socks[sid].peer_closed {
                return if written > 0 { written as i64 } else { -EPIPE };
            }
            let peer = tbl.socks[sid].peer;
            if peer >= MAX_UNIX_SOCKS || !tbl.socks[peer].used {
                return if written > 0 { written as i64 } else { -EPIPE };
            }
            while written < src.len() && tbl.socks[peer].push_rx(src[written]) {
                written += 1;
            }
            if written > 0 {
                wake_poll_waiters_locked(&mut tbl);
            }
            if written == src.len() || nonblock {
                return if written > 0 { written as i64 } else { -EAGAIN };
            }
            tbl.poll_waiters[tid] = true;
            unsafe { sched_prepare_block_current() };
        }
        unsafe { sched_block_current() };
    }
    written as i64
}

pub(in crate::posix) fn unix_sock_recv_bytes(sid: usize, nonblock: bool, dst: &mut [u8], tid: usize) -> i64 {
    if sid >= MAX_UNIX_SOCKS { return -EBADF; }
    loop {
        {
            let mut tbl = POSIX_LOCK.lock();
            if !tbl.socks[sid].used || tbl.socks[sid].state != UnixSockState::Connected {
                return -ENOTCONN;
            }
            if tbl.socks[sid].rx_len > 0 {
                let mut n = 0usize;
                while n < dst.len() {
                    let Some(b) = tbl.socks[sid].pop_rx() else { break };
                    dst[n] = b;
                    n += 1;
                }
                wake_poll_waiters_locked(&mut tbl);
                return n as i64;
            }
            if tbl.socks[sid].peer_closed || tbl.socks[sid].shut_rd {
                return 0;
            }
            if nonblock {
                return -EAGAIN;
            }
            tbl.poll_waiters[tid] = true;
            unsafe { sched_prepare_block_current() };
        }
        unsafe { sched_block_current() };
    }
}

pub(in crate::posix) fn sys_unix_sendmsg(fd: i64, msg_ptr: u64, flags: u64) -> i64 {
    if fd < 0 || (fd as usize) >= MAX_FDS { return -EBADF; }
    let Some(msg) = read_user::<LinuxMsgHdr>(msg_ptr) else { return -EFAULT; };
    let tid = current_tid();
    let ent = {
        let mut tbl = POSIX_LOCK.lock();
        ensure_task_init(&mut tbl.tasks[tid], tid);
        tbl.tasks[tid].fds[fd as usize]
    };
    if ent.kind != FdKind::UnixSock || ent.aux_id >= MAX_UNIX_SOCKS { return -ENOTSOCK; }
    let sid = ent.aux_id;
    let nonblock = (ent.flags & O_NONBLOCK) != 0 || (flags & 0x40) != 0; // MSG_DONTWAIT = 0x40

    // Parse SCM_RIGHTS control messages if present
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
                let tbl = POSIX_LOCK.lock();
                for i in 0..nfds {
                    if pass_cnt >= UNIX_MAX_PASS_FDS { break; }
                    let Some(pfd) = read_user::<i32>(msg.msg_control + data_off + (i * 4) as u64) else {
                        return -EFAULT;
                    };
                    if pfd < 0 || (pfd as usize) >= MAX_FDS { return -EBADF; }
                    let fent = tbl.tasks[tid].fds[pfd as usize];
                    if fent.kind == FdKind::Empty { return -EBADF; }
                    pass_entries[pass_cnt] = fent;
                    pass_cnt += 1;
                }
            }
            let step = (ch.cmsg_len + 7) & !7;
            if step == 0 { break; }
            off += step;
        }
    }

    if pass_cnt > 0 {
        let mut tbl = POSIX_LOCK.lock();
        if !tbl.socks[sid].used || tbl.socks[sid].state != UnixSockState::Connected {
            return -ENOTCONN;
        }
        let peer = tbl.socks[sid].peer;
        if peer >= MAX_UNIX_SOCKS || !tbl.socks[peer].used || tbl.socks[sid].peer_closed {
            return -EPIPE;
        }
        if tbl.socks[peer].passed_len + pass_cnt > UNIX_MAX_PASS_FDS {
            return -EAGAIN;
        }
        for i in 0..pass_cnt {
            retain_fd_entry_locked(&mut tbl, &pass_entries[i]);
            let idx = tbl.socks[peer].passed_len;
            tbl.socks[peer].passed_fds[idx] = pass_entries[i];
            tbl.socks[peer].passed_len += 1;
        }
        wake_poll_waiters_locked(&mut tbl);
    }

    let mut total = 0i64;
    for i in 0..msg.msg_iovlen {
        let Some(iov) = read_user::<IoVec>(msg.msg_iov + i * size_of::<IoVec>() as u64) else {
            return -EFAULT;
        };
        if iov.iov_len == 0 { continue; }
        let Some(src) = user_slice(iov.iov_base, iov.iov_len) else { return -EFAULT; };
        let w = unix_sock_send_bytes(sid, nonblock || total > 0, src, tid);
        if w < 0 {
            return if total > 0 { total } else { w };
        }
        total += w;
        if (w as u64) < iov.iov_len { break; }
    }
    total
}

pub(in crate::posix) fn sys_unix_recvmsg(fd: i64, msg_ptr: u64, flags: u64) -> i64 {
    if fd < 0 || (fd as usize) >= MAX_FDS { return -EBADF; }
    let Some(mut msg) = read_user::<LinuxMsgHdr>(msg_ptr) else { return -EFAULT; };
    let tid = current_tid();
    let ent = {
        let mut tbl = POSIX_LOCK.lock();
        ensure_task_init(&mut tbl.tasks[tid], tid);
        tbl.tasks[tid].fds[fd as usize]
    };
    if ent.kind != FdKind::UnixSock || ent.aux_id >= MAX_UNIX_SOCKS { return -ENOTSOCK; }
    let sid = ent.aux_id;
    let nonblock = (ent.flags & O_NONBLOCK) != 0 || (flags & 0x40) != 0;

    let mut total = 0i64;
    for i in 0..msg.msg_iovlen {
        let Some(iov) = read_user::<IoVec>(msg.msg_iov + i * size_of::<IoVec>() as u64) else {
            return -EFAULT;
        };
        if iov.iov_len == 0 { continue; }
        let Some(dst) = user_slice_mut(iov.iov_base, iov.iov_len) else { return -EFAULT; };
        let r = unix_sock_recv_bytes(sid, nonblock || total > 0, dst, tid);
        if r < 0 {
            return if total > 0 { total } else { r };
        }
        total += r;
        if (r as u64) < iov.iov_len { break; }
    }

    // Deliver any passed SCM_RIGHTS FDs
    let mut ctrl_written = 0u64;
    if msg.msg_control != 0 && msg.msg_controllen >= size_of::<LinuxCMsgHdr>() as u64 {
        let mut tbl = POSIX_LOCK.lock();
        let avail_fds = tbl.socks[sid].passed_len;
        if avail_fds > 0 {
            let max_fit = ((msg.msg_controllen as usize) - size_of::<LinuxCMsgHdr>()) / 4;
            let take = avail_fds.min(max_fit);
            if take > 0 {
                let cmsg_len = size_of::<LinuxCMsgHdr>() + take * 4;
                let ch = LinuxCMsgHdr {
                    cmsg_len: cmsg_len as u64,
                    cmsg_level: SOL_SOCKET,
                    cmsg_type: SCM_RIGHTS,
                };
                if !write_user(msg.msg_control, &ch) { return -EFAULT; }
                let data_base = msg.msg_control + size_of::<LinuxCMsgHdr>() as u64;
                for i in 0..take {
                    let fent = tbl.socks[sid].passed_fds[i];
                    let new_fd = if let Some(nfd) = alloc_fd_in_task(&mut tbl.tasks[tid], 3) {
                        tbl.tasks[tid].fds[nfd] = fent;
                        tbl.tasks[tid].fds[nfd].fd_flags = if (flags & 0x40000000) != 0 { FD_CLOEXEC } else { 0 };
                        nfd as i32
                    } else {
                        release_fd_entry_locked(&mut tbl, fent);
                        -1
                    };
                    let _ = write_user(data_base + (i * 4) as u64, &new_fd);
                }
                for i in take..avail_fds {
                    tbl.socks[sid].passed_fds[i - take] = tbl.socks[sid].passed_fds[i];
                }
                tbl.socks[sid].passed_len -= take;
                ctrl_written = ((cmsg_len + 7) & !7) as u64;
                if ctrl_written > msg.msg_controllen {
                    ctrl_written = cmsg_len as u64;
                }
            }
        }
    }
    msg.msg_controllen = ctrl_written;
    msg.msg_flags = 0;
    let _ = write_user(msg_ptr, &msg);
    total
}

