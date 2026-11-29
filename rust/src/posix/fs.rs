use crate::ext4;
use crate::ffi::{free, kbd_wait_char, malloc, sched_block_current, sched_current_exe_path, sched_get_total_ticks, sched_prepare_block_current, sched_yield};
use crate::syscall::sys_write;
use super::constants::*;
use super::types::*;
use super::uaccess::*;
use super::ipc::wake_poll_waiters_locked;
use super::net::{unix_sock_recv_bytes, unix_sock_send_bytes};
use super::{current_tid, ensure_task_init};

pub(in crate::posix) fn resolve_path_buf(cwd: &[u8], rel: &str, out: &mut [u8; MAX_PATH]) -> usize {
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

pub(in crate::posix) fn path_str(buf: &[u8; MAX_PATH], len: usize) -> &str {
    core::str::from_utf8(&buf[..len]).unwrap_or("/")
}

pub(in crate::posix) fn resolve_at(dirfd: i64, raw_path: &str, out: &mut [u8; MAX_PATH]) -> Result<usize, i64> {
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

pub(in crate::posix) fn fill_stat_for_path(path: &str, st: &mut LinuxStat) -> i64 {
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

pub(in crate::posix) fn alloc_fd_in_task(t: &mut TaskPosix, min_fd: usize) -> Option<usize> {
    for fd in min_fd..MAX_FDS {
        if t.fds[fd].kind == FdKind::Empty {
            return Some(fd);
        }
    }
    None
}

pub(in crate::posix) fn retain_fd_entry_locked(tbl: &mut PosixTable, ent: &FdEntry) {
    if ent.kind == FdKind::PipeRead && ent.aux_id < MAX_PIPES {
        tbl.pipes[ent.aux_id].readers += 1;
    } else if ent.kind == FdKind::PipeWrite && ent.aux_id < MAX_PIPES {
        tbl.pipes[ent.aux_id].writers += 1;
    } else if ent.kind == FdKind::EventFd && ent.aux_id < MAX_EVENTFDS {
        tbl.eventfds[ent.aux_id].refs += 1;
    } else if ent.kind == FdKind::MemFd && ent.aux_id < MAX_MEMFDS {
        tbl.memfds[ent.aux_id].refs += 1;
    } else if ent.kind == FdKind::UnixSock && ent.aux_id < MAX_UNIX_SOCKS {
        tbl.socks[ent.aux_id].refs += 1;
    }
}

pub(in crate::posix) fn release_fd_entry_locked(tbl: &mut PosixTable, ent: FdEntry) {
    if ent.kind == FdKind::PipeRead && ent.aux_id < MAX_PIPES {
        let p = &mut tbl.pipes[ent.aux_id];
        if p.readers > 0 {
            p.readers -= 1;
        }
        if p.readers == 0 && p.writers == 0 {
            p.used = false;
        }
        wake_poll_waiters_locked(tbl);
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
    } else if ent.kind == FdKind::MemFd && ent.aux_id < MAX_MEMFDS {
        let m = &mut tbl.memfds[ent.aux_id];
        if m.refs > 0 { m.refs -= 1; }
        if m.refs == 0 {
            if m.raw_ptr != 0 {
                unsafe { free(m.raw_ptr as *mut u8) };
            }
            *m = MemFdState::empty();
        }
    } else if ent.kind == FdKind::UnixSock && ent.aux_id < MAX_UNIX_SOCKS {
        let sid = ent.aux_id;
        if tbl.socks[sid].refs > 0 {
            tbl.socks[sid].refs -= 1;
        }
        if tbl.socks[sid].refs == 0 {
            let peer = tbl.socks[sid].peer;
            let state = tbl.socks[sid].state;
            let pass_len = tbl.socks[sid].passed_len;
            let pass_copy = tbl.socks[sid].passed_fds;
            let accept_len = tbl.socks[sid].accept_len;
            let accept_copy = tbl.socks[sid].accept_queue;
            tbl.socks[sid] = UnixSock::empty();
            if peer < MAX_UNIX_SOCKS && tbl.socks[peer].used {
                tbl.socks[peer].peer_closed = true;
                if tbl.socks[peer].peer == sid {
                    tbl.socks[peer].peer = usize::MAX;
                }
            }
            if state == UnixSockState::Listening {
                for i in 0..accept_len {
                    let cid = accept_copy[i];
                    if cid < MAX_UNIX_SOCKS && tbl.socks[cid].used {
                        let cpeer = tbl.socks[cid].peer;
                        if cpeer < MAX_UNIX_SOCKS && tbl.socks[cpeer].used {
                            tbl.socks[cpeer].peer_closed = true;
                        }
                        tbl.socks[cid] = UnixSock::empty();
                    }
                }
            }
            for i in 0..pass_len {
                release_fd_entry_locked(tbl, pass_copy[i]);
            }
            wake_poll_waiters_locked(tbl);
        }
    }
}

pub(in crate::posix) fn close_fd_locked(tbl: &mut PosixTable, tid: usize, fd: usize) -> i64 {
    let ent = tbl.tasks[tid].fds[fd];
    if ent.kind == FdKind::Empty {
        return -EBADF;
    }
    tbl.tasks[tid].fds[fd] = FdEntry::empty();
    release_fd_entry_locked(tbl, ent);
    0
}

pub(in crate::posix) fn parse_pts_index(path: &str) -> Option<usize> {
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

pub(in crate::posix) fn sys_posix_open(dirfd: i64, pathname_ptr: u64, flags: u64) -> i64 {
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

pub(in crate::posix) fn sys_posix_read_at(fd: i64, buf_ptr: u64, count: u64, explicit_off: Option<usize>) -> i64 {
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
                {
                    let mut tbl = POSIX_LOCK.lock();
                    let p = &mut tbl.pipes[pid];
                    if p.len > 0 {
                        let take = p.len.min(dst.len());
                        for i in 0..take {
                            dst[i] = p.buf[p.tail];
                            p.tail = (p.tail + 1) % PIPE_BUF_SIZE;
                        }
                        p.len -= take;
                        wake_poll_waiters_locked(&mut tbl);
                        return take as i64;
                    }
                    if p.writers == 0 {
                        return 0;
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
            loop {
                {
                    let mut tbl = POSIX_LOCK.lock();
                    let p = &mut tbl.ptys[pid];
                    if p.s2m_len > 0 {
                        let mut n = 0usize;
                        while n < dst.len() {
                            let Some(b) = p.pop_s2m() else { break };
                            dst[n] = b;
                            n += 1;
                        }
                        wake_poll_waiters_locked(&mut tbl);
                        return n as i64;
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
        FdKind::PtySlave => {
            let pid = entry.aux_id;
            if pid >= MAX_PTYS {
                return -EBADF;
            }
            loop {
                {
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
                        wake_poll_waiters_locked(&mut tbl);
                        return n as i64;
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
        FdKind::MemFd => {
            let mid = entry.aux_id;
            if mid >= MAX_MEMFDS {
                return -EBADF;
            }
            let mut tbl = POSIX_LOCK.lock();
            let m = tbl.memfds[mid];
            if !m.used {
                return -EBADF;
            }
            let off = explicit_off.unwrap_or(entry.offset);
            if off >= m.size || m.aligned_ptr == 0 {
                return 0;
            }
            let n = (m.size - off).min(dst.len());
            unsafe {
                let src = core::slice::from_raw_parts((m.aligned_ptr + off) as *const u8, n);
                dst[..n].copy_from_slice(src);
            }
            if explicit_off.is_none() {
                tbl.tasks[tid].fds[fd as usize].offset += n;
            }
            n as i64
        }
        FdKind::UnixSock => unix_sock_recv_bytes(entry.aux_id, (entry.flags & O_NONBLOCK) != 0, dst, tid),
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

pub(in crate::posix) fn sys_posix_write_at(fd: i64, buf_ptr: u64, count: u64, explicit_off: Option<usize>) -> i64 {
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
                tbl.poll_waiters[tid] = true;
                unsafe { sched_prepare_block_current() };
                drop(tbl);
                unsafe { sched_block_current() };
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
            if n > 0 {
                wake_poll_waiters_locked(&mut tbl);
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
            if n > 0 {
                wake_poll_waiters_locked(&mut tbl);
            }
            n as i64
        }
        FdKind::MemFd => {
            let mid = entry.aux_id;
            if mid >= MAX_MEMFDS {
                return -EBADF;
            }
            let off = explicit_off.unwrap_or(entry.offset);
            let need_end = off.saturating_add(src.len());
            if need_end > MEMFD_MAX_SIZE {
                return -EINVAL;
            }
            let r = memfd_ensure_cap(mid, need_end);
            if r < 0 {
                return r;
            }
            let mut tbl = POSIX_LOCK.lock();
            let m = &mut tbl.memfds[mid];
            if !m.used || m.aligned_ptr == 0 {
                return -EBADF;
            }
            unsafe {
                let dst = core::slice::from_raw_parts_mut((m.aligned_ptr + off) as *mut u8, src.len());
                dst.copy_from_slice(src);
            }
            if need_end > m.size {
                m.size = need_end;
            }
            if explicit_off.is_none() {
                tbl.tasks[tid].fds[fd as usize].offset = off + src.len();
            }
            src.len() as i64
        }
        FdKind::UnixSock => unix_sock_send_bytes(entry.aux_id, (entry.flags & O_NONBLOCK) != 0, src, tid),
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


pub(in crate::posix) fn sys_posix_rename(old_dirfd: i64, old_ptr: u64, new_dirfd: i64, new_ptr: u64) -> i64 {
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

pub(in crate::posix) fn sys_posix_dup_common(oldfd: i64, min_fd: usize, cloexec: bool) -> i64 {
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


pub(in crate::posix) fn sys_posix_readlink(dirfd: i64, path_ptr: u64, buf_ptr: u64, bufsiz: u64) -> i64 {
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

pub(in crate::posix) fn memfd_ensure_cap(mid: usize, need: usize) -> i64 {
    if mid >= MAX_MEMFDS || need > MEMFD_MAX_SIZE {
        return -EINVAL;
    }
    let cur_cap = {
        let tbl = POSIX_LOCK.lock();
        if !tbl.memfds[mid].used {
            return -EBADF;
        }
        tbl.memfds[mid].cap
    };
    if need <= cur_cap {
        return 0;
    }
    let new_cap = ((need.max(4096)) + 4095) & !4095;
    let raw = unsafe { malloc(new_cap + 4096) };
    if raw.is_null() {
        return -ENOMEM;
    }
    let aligned = ((raw as usize) + 4095) & !4095;
    unsafe { core::ptr::write_bytes(aligned as *mut u8, 0, new_cap) };

    let mut tbl = POSIX_LOCK.lock();
    let m = &mut tbl.memfds[mid];
    if !m.used {
        drop(tbl);
        unsafe { free(raw) };
        return -EBADF;
    }
    if new_cap <= m.cap {
        drop(tbl);
        unsafe { free(raw) };
        return 0;
    }
    let old_raw = m.raw_ptr;
    if m.aligned_ptr != 0 && m.size > 0 {
        let copy_n = m.size.min(new_cap);
        unsafe {
            let src = core::slice::from_raw_parts(m.aligned_ptr as *const u8, copy_n);
            let dst = core::slice::from_raw_parts_mut(aligned as *mut u8, copy_n);
            dst.copy_from_slice(src);
        }
    }
    m.raw_ptr = raw as usize;
    m.aligned_ptr = aligned;
    m.cap = new_cap;
    drop(tbl);
    if old_raw != 0 {
        unsafe { free(old_raw as *mut u8) };
    }
    0
}

pub(in crate::posix) fn sys_posix_memfd_create(_name_ptr: u64, flags: u64) -> i64 {
    let tid = current_tid();
    let mut tbl = POSIX_LOCK.lock();
    ensure_task_init(&mut tbl.tasks[tid], tid);
    let mut slot = None;
    for i in 0..MAX_MEMFDS {
        if !tbl.memfds[i].used {
            tbl.memfds[i] = MemFdState {
                used: true,
                refs: 1,
                raw_ptr: 0,
                aligned_ptr: 0,
                size: 0,
                cap: 0,
            };
            slot = Some(i);
            break;
        }
    }
    let Some(mid) = slot else { return -EMFILE; };
    let Some(fd) = alloc_fd_in_task(&mut tbl.tasks[tid], 3) else {
        tbl.memfds[mid] = MemFdState::empty();
        return -EMFILE;
    };
    tbl.tasks[tid].fds[fd] = FdEntry {
        kind: FdKind::MemFd,
        flags: O_RDWR,
        fd_flags: if (flags & 1) != 0 { FD_CLOEXEC } else { 0 }, // MFD_CLOEXEC = 1
        offset: 0,
        aux_id: mid,
        path_len: 0,
        path: [0; MAX_PATH],
    };
    fd as i64
}

pub(in crate::posix) fn sys_posix_ftruncate(fd: i64, length: i64) -> i64 {
    if fd < 0 || (fd as usize) >= MAX_FDS {
        return -EBADF;
    }
    if length < 0 || (length as usize) > MEMFD_MAX_SIZE {
        return -EINVAL;
    }
    let tid = current_tid();
    let ent = {
        let mut tbl = POSIX_LOCK.lock();
        ensure_task_init(&mut tbl.tasks[tid], tid);
        tbl.tasks[tid].fds[fd as usize]
    };
    if ent.kind == FdKind::MemFd {
        let len_u = length as usize;
        if len_u > 0 {
            let r = memfd_ensure_cap(ent.aux_id, len_u);
            if r < 0 { return r; }
        }
        let mut tbl = POSIX_LOCK.lock();
        if ent.aux_id < MAX_MEMFDS && tbl.memfds[ent.aux_id].used {
            tbl.memfds[ent.aux_id].size = len_u;
            return 0;
        }
        return -EBADF;
    }
    0
}

