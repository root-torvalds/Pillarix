use crate::ext4;
use crate::ffi::{free, kbd_wait_char, malloc, sched_block_current, sched_current_exe_path, sched_get_total_ticks, sched_prepare_block_current, sched_yield};
use crate::syscall::sys_write_inner;
use super::constants::*;
use super::types::*;
use super::uaccess::*;
use super::arena::{EXT4_IO, WAITQ_INLINE_CAP, next_random_u64, set_poll_waiter, wake_poll_waiters, wake_waitqueue_batch};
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
    let Some(tlock) = TASKS.get_or_alloc(tid) else { return Err(-ENOMEM); };
    let mut t = tlock.lock();
    ensure_task_init(&mut t, tid);
    if raw_path.starts_with('/') || dirfd == AT_FDCWD {
        let cwd = t.cwd;
        let clen = t.cwd_len;
        Ok(resolve_path_buf(&cwd[..clen], raw_path, out))
    } else if dirfd >= 0 {
        let Some(dfd) = t.fd_get(dirfd as usize) else {
            return Err(-EBADF);
        };
        if dfd.kind != FdKind::Dir {
            return Err(-ENOTDIR);
        }
        Ok(resolve_path_buf(&dfd.path[..dfd.path_len], raw_path, out))
    } else {
        Err(-EBADF)
    }
}


pub(in crate::posix) fn check_posix_perm(path: &str, want_r: bool, want_w: bool) -> bool {
    if crate::posix::current_is_root() {
        return true;
    }
    let uid = crate::posix::current_uid() as u16;
    let gid = crate::posix::current_gid() as u16;
    if let Some((_, mode, fuid, fgid)) = ext4::ext4_get_inode_meta(path) {
        let shift = if uid == fuid { 6 } else if gid == fgid { 3 } else { 0 };
        let p = (mode >> shift) & 0o7;
        if want_r && (p & 0o4) == 0 { return false; }
        if want_w && (p & 0o2) == 0 { return false; }
        return true;
    }
    if want_w {
        let (dir, _) = ext4::ext4_split_path(path);
        if let Some((_, dmode, duid, dgid)) = ext4::ext4_get_inode_meta(dir) {
            let shift = if uid == duid { 6 } else if gid == dgid { 3 } else { 0 };
            let p = (dmode >> shift) & 0o7;
            return (p & 0o2) != 0;
        }
        return false;
    }
    true
}

pub(in crate::posix) fn check_posix_unlink_perm(path: &str) -> bool {
    if crate::posix::current_is_root() {
        return true;
    }
    let uid = crate::posix::current_uid() as u16;
    let gid = crate::posix::current_gid() as u16;
    let (dir, _) = ext4::ext4_split_path(path);
    let Some((_, dmode, duid, dgid)) = ext4::ext4_get_inode_meta(dir) else {
        return false;
    };
    let shift = if uid == duid { 6 } else if gid == dgid { 3 } else { 0 };
    let p = (dmode >> shift) & 0o7;
    if (p & 0o2) == 0 {
        return false;
    }
    if (dmode & 0o1000) != 0 {
        if let Some((_, _, fuid, _)) = ext4::ext4_get_inode_meta(path) {
            if uid != duid && uid != fuid {
                return false;
            }
        }
    }
    true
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
        let mut io = EXT4_IO.lock();
        let Some(buf) = io.ensure_buf(FILE_IO_BUF) else { return -ENOMEM; };
        let n = ext4::ext4_read_file_to_buffer(path, buf);
        if n < 0 { 0 } else { n as i64 }
    };

    let (meta_mode, meta_uid, meta_gid) = ext4::ext4_get_inode_meta(path)
        .map(|(_, m, u, g)| (m as u32, u as u32, g as u32))
        .unwrap_or((if is_dir { 0o040755 } else { 0o100644 }, 0, 0));

    *st = LinuxStat {
        st_dev: 1,
        st_ino: ino as u64,
        st_nlink: 1,
        st_mode: meta_mode,
        st_uid: meta_uid,
        st_gid: meta_gid,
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
    let limit = (t.rlimit_nofile[0] as usize).min(t.rlimit_nofile[1] as usize).max(INITIAL_FDS);
    if min_fd >= limit {
        return None;
    }
    let cur_len = t.fd_len();
    for fd in min_fd..cur_len.min(limit) {
        if let Some(ent) = t.fd_get(fd) {
            if ent.kind == FdKind::Empty {
                return Some(fd);
            }
        }
    }
    let grow_to = min_fd.max(cur_len);
    if grow_to >= limit {
        return None;
    }
    if t.fds.ensure_len(grow_to + 1, FdEntry::empty()) {
        Some(grow_to)
    } else {
        None
    }
}

pub(in crate::posix) fn retain_fd_entry(ent: &FdEntry) {
    match ent.kind {
        FdKind::PipeRead => {
            if let Some(pl) = PIPES.get_existing(ent.aux_id) {
                pl.lock().readers += 1;
            }
        }
        FdKind::PipeWrite => {
            if let Some(pl) = PIPES.get_existing(ent.aux_id) {
                pl.lock().writers += 1;
            }
        }
        FdKind::EventFd => {
            if let Some(el) = EVENTFDS.get_existing(ent.aux_id) {
                el.lock().refs += 1;
            }
        }
        FdKind::MemFd => {
            if let Some(ml) = MEMFDS.get_existing(ent.aux_id) {
                ml.lock().refs += 1;
            }
        }
        FdKind::UnixSock => {
            if let Some(sl) = UNIX_SOCKS.get_existing(ent.aux_id) {
                sl.lock().refs += 1;
            }
        }
        _ => {}
    }
}

pub(in crate::posix) fn release_fd_entry(ent: FdEntry) {
    match ent.kind {
        FdKind::PipeRead => {
            let mut wq_buf = [0i32; WAITQ_INLINE_CAP];
            let mut wq_len = 0usize;
            let mut wq_ov = false;
            if let Some(pl) = PIPES.get_existing(ent.aux_id) {
                let mut p = pl.lock();
                if p.readers > 0 {
                    p.readers -= 1;
                }
                (wq_len, wq_ov) = p.waiters.drain(&mut wq_buf);
                if p.readers == 0 && p.writers == 0 {
                    p.used = false;
                }
            }
            wake_waitqueue_batch(&wq_buf[..wq_len], wq_ov);
        }
        FdKind::PipeWrite => {
            let mut wq_buf = [0i32; WAITQ_INLINE_CAP];
            let mut wq_len = 0usize;
            let mut wq_ov = false;
            if let Some(pl) = PIPES.get_existing(ent.aux_id) {
                let mut p = pl.lock();
                if p.writers > 0 {
                    p.writers -= 1;
                }
                (wq_len, wq_ov) = p.waiters.drain(&mut wq_buf);
                if p.readers == 0 && p.writers == 0 {
                    p.used = false;
                }
            }
            wake_waitqueue_batch(&wq_buf[..wq_len], wq_ov);
        }
        FdKind::EventFd => {
            if let Some(el) = EVENTFDS.get_existing(ent.aux_id) {
                let mut e = el.lock();
                if e.refs > 0 { e.refs -= 1; }
                if e.refs == 0 { e.used = false; }
            }
        }
        FdKind::PtyMaster => {
            if let Some(pl) = PTYS.get_existing(ent.aux_id) {
                pl.lock().used = false;
            }
        }
        FdKind::MemFd => {
            let to_free = if let Some(ml) = MEMFDS.get_existing(ent.aux_id) {
                let mut m = ml.lock();
                if m.refs > 0 { m.refs -= 1; }
                if m.refs == 0 {
                    let raw = m.raw_ptr;
                    *m = MemFdState::empty();
                    raw
                } else {
                    0
                }
            } else {
                0
            };
            if to_free != 0 {
                unsafe { free(to_free as *mut u8) };
            }
        }
        FdKind::UnixSock => {
            let sid = ent.aux_id;
            let cleared = if let Some(sl) = UNIX_SOCKS.get_existing(sid) {
                let mut sk = sl.lock();
                if sk.refs > 0 {
                    sk.refs -= 1;
                }
                if sk.refs == 0 {
                    let peer = sk.peer;
                    let state = sk.state;
                    let pass_len = sk.passed_len;
                    let pass_copy = sk.passed_fds;
                    let accept_len = sk.accept_len;
                    let accept_copy = sk.accept_queue;
                    *sk = UnixSock::empty();
                    Some((peer, state, pass_len, pass_copy, accept_len, accept_copy))
                } else {
                    None
                }
            } else {
                None
            };

            if let Some((peer, state, pass_len, pass_copy, accept_len, accept_copy)) = cleared {
                if peer != usize::MAX {
                    if let Some(pl) = UNIX_SOCKS.get_existing(peer) {
                        let mut psk = pl.lock();
                        if psk.used {
                            psk.peer_closed = true;
                            if psk.peer == sid {
                                psk.peer = usize::MAX;
                            }
                        }
                    }
                }
                if state == UnixSockState::Listening {
                    for i in 0..accept_len {
                        let cid = accept_copy[i];
                        if let Some(cl) = UNIX_SOCKS.get_existing(cid) {
                            let cpeer = {
                                let mut csk = cl.lock();
                                let cp = csk.peer;
                                *csk = UnixSock::empty();
                                cp
                            };
                            if cpeer != usize::MAX {
                                if let Some(cpl) = UNIX_SOCKS.get_existing(cpeer) {
                                    let mut cpsk = cpl.lock();
                                    if cpsk.used {
                                        cpsk.peer_closed = true;
                                    }
                                }
                            }
                        }
                    }
                }
                for i in 0..pass_len {
                    if pass_copy[i].kind != FdKind::UnixSock {
                        release_fd_entry(pass_copy[i]);
                    } else if let Some(psl) = UNIX_SOCKS.get_existing(pass_copy[i].aux_id) {
                        let mut psk = psl.lock();
                        if psk.refs > 0 { psk.refs -= 1; }
                        if psk.refs == 0 { *psk = UnixSock::empty(); }
                    }
                }
                wake_poll_waiters();
            }
        }
        _ => {}
    }
}

pub(in crate::posix) fn close_fd_in_task(tid: usize, fd: usize) -> i64 {
    let ent = {
        let Some(tlock) = TASKS.get_existing(tid) else { return -EBADF; };
        let mut t = tlock.lock();
        let Some(e) = t.fd_get(fd) else { return -EBADF; };
        if e.kind == FdKind::Empty {
            return -EBADF;
        }
        if let Some(slot) = t.fd_get_mut(fd) {
            *slot = FdEntry::empty();
        }
        e
    };
    release_fd_entry(ent);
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
    if val < PTYS.allocated_len() { Some(val) } else { None }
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

    if path == "/dev/null" || path == "/dev/zero" || path == "/dev/urandom" {
        let Some(tlock) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
        let mut t = tlock.lock();
        ensure_task_init(&mut t, tid);
        let Some(fd) = alloc_fd_in_task(&mut t, 3) else {
            return -EMFILE;
        };
        let kind = match path {
            "/dev/null" => FdKind::DevNull,
            "/dev/zero" => FdKind::DevZero,
            _ => FdKind::DevUrandom,
        };
        if let Some(slot) = t.fd_get_mut(fd) {
            *slot = FdEntry {
                kind,
                flags,
                fd_flags: if (flags & O_CLOEXEC) != 0 { FD_CLOEXEC } else { 0 },
                offset: 0,
                aux_id: 0,
                path_len: rlen,
                path: resolved,
            };
        }
        return fd as i64;
    }

    if path == "/dev/ptmx" {
        let Some(pid) = PTYS.alloc_slot(|p| p.used, |p| p.init_defaults()) else {
            return -EMFILE;
        };
        let Some(tlock) = TASKS.get_or_alloc(tid) else {
            if let Some(pl) = PTYS.get_existing(pid) { pl.lock().used = false; }
            return -ENOMEM;
        };
        let mut t = tlock.lock();
        ensure_task_init(&mut t, tid);
        let Some(fd) = alloc_fd_in_task(&mut t, 3) else {
            drop(t);
            if let Some(pl) = PTYS.get_existing(pid) { pl.lock().used = false; }
            return -EMFILE;
        };
        if let Some(slot) = t.fd_get_mut(fd) {
            *slot = FdEntry {
                kind: FdKind::PtyMaster,
                flags,
                fd_flags: if (flags & O_CLOEXEC) != 0 { FD_CLOEXEC } else { 0 },
                offset: 0,
                aux_id: pid,
                path_len: rlen,
                path: resolved,
            };
        }
        return fd as i64;
    }

    if let Some(pid) = parse_pts_index(path) {
        let Some(pl) = PTYS.get_existing(pid) else { return -ENOENT; };
        {
            let p = pl.lock();
            if !p.used || p.locked {
                return -ENOENT;
            }
        }
        let Some(tlock) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
        let mut t = tlock.lock();
        ensure_task_init(&mut t, tid);
        let Some(fd) = alloc_fd_in_task(&mut t, 3) else {
            return -EMFILE;
        };
        if let Some(slot) = t.fd_get_mut(fd) {
            *slot = FdEntry {
                kind: FdKind::PtySlave,
                flags,
                fd_flags: if (flags & O_CLOEXEC) != 0 { FD_CLOEXEC } else { 0 },
                offset: 0,
                aux_id: pid,
                path_len: rlen,
                path: resolved,
            };
        }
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
    let acc = flags & O_ACCMODE;
    let want_r = acc == O_RDONLY || acc == O_RDWR;
    let want_w = acc == O_WRONLY || acc == O_RDWR;
    if !exists {
        if (flags & O_CREAT) != 0 {
            if !check_posix_perm(path, false, true) {
                return -EACCES;
            }
            let (dir, name) = ext4::ext4_split_path(path);
            let mode = if path == "/etc/users.db" { ext4::EXT4_MODE_FILE_PRIVATE } else { ext4::EXT4_MODE_FILE };
            let cr = ext4::ext4_create_file(dir, name, mode, &[]);
            if cr < 0 {
                return -EACCES;
            }
            let _ = ext4::ext4_set_inode_meta(
                path,
                Some(mode),
                Some(crate::posix::current_uid() as u16),
                Some(crate::posix::current_gid() as u16),
            );
        } else {
            return -ENOENT;
        }
    } else {
        if !check_posix_perm(path, want_r, want_w) {
            return -EACCES;
        }
        if (flags & O_TRUNC) != 0 && !is_dir && want_w {
            let (dir, name) = ext4::ext4_split_path(path);
            let _ = ext4::ext4_create_file(dir, name, ext4::EXT4_MODE_FILE, &[]);
        }
    }

    let mut initial_off = 0usize;
    if !is_dir && (flags & O_APPEND) != 0 {
        let mut io = EXT4_IO.lock();
        if let Some(buf) = io.ensure_buf(FILE_IO_BUF) {
            let n = ext4::ext4_read_file_to_buffer(path, buf);
            if n > 0 {
                initial_off = n as usize;
            }
        }
    }

    let Some(tlock) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
    let mut t = tlock.lock();
    ensure_task_init(&mut t, tid);
    let Some(fd) = alloc_fd_in_task(&mut t, 3) else {
        return -EMFILE;
    };
    if let Some(slot) = t.fd_get_mut(fd) {
        *slot = FdEntry {
            kind: if is_dir { FdKind::Dir } else { FdKind::File },
            flags,
            fd_flags: if (flags & O_CLOEXEC) != 0 { FD_CLOEXEC } else { 0 },
            offset: initial_off,
            aux_id: 0,
            path_len: rlen,
            path: resolved,
        };
    }
    fd as i64
}

pub(in crate::posix) fn sys_posix_read_at(fd: i64, buf_ptr: u64, count: u64, explicit_off: Option<usize>) -> i64 {
    if count == 0 {
        return 0;
    }
    if fd < 0 {
        return -EBADF;
    }
    let Ok(len) = usize::try_from(count) else {
        return -EFAULT;
    };
    if !user_range_writable(buf_ptr, count) {
        return -EFAULT;
    }
    if len <= USER_BOUNCE_STACK_LEN {
        let mut sbuf = [0u8; USER_BOUNCE_STACK_LEN];
        let n = sys_posix_read_at_inner(fd, &mut sbuf[..len], explicit_off);
        if n > 0 && !copy_bytes_to_user(buf_ptr, &sbuf[..(n as usize).min(len)]) {
            return -EFAULT;
        }
        n
    } else {
        let Some(mut kbuf) = KernelBuf::new_zeroed(len) else {
            return -ENOMEM;
        };
        let n = sys_posix_read_at_inner(fd, kbuf.as_mut_slice(), explicit_off);
        if n > 0 && !copy_bytes_to_user(buf_ptr, &kbuf.as_slice()[..(n as usize).min(len)]) {
            return -EFAULT;
        }
        n
    }
}

fn sys_posix_read_at_inner(fd: i64, dst: &mut [u8], explicit_off: Option<usize>) -> i64 {
    if fd < 0 {
        return -EBADF;
    }

    let tid = current_tid();
    let (entry, canonical) = {
        let Some(tlock) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
        let mut t = tlock.lock();
        ensure_task_init(&mut t, tid);
        let Some(e) = t.fd_get(fd as usize) else { return -EBADF; };
        (e, t.is_canonical())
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
            let mut s = next_random_u64() ^ unsafe { sched_get_total_ticks() };
            for b in dst.iter_mut() {
                s ^= s << 13;
                s ^= s >> 7;
                s ^= s << 17;
                *b = (s & 0xFF) as u8;
            }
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
            if dst.len() < 8 {
                return -EINVAL;
            }
            let Some(elock) = EVENTFDS.get_existing(eid) else { return -EBADF; };
            loop {
                set_poll_waiter(tid, true);
                unsafe { sched_prepare_block_current() };
                {
                    let mut e = elock.lock();
                    if !e.used { return -EBADF; }
                    if e.counter > 0 {
                        let val = if e.semaphore {
                            e.counter -= 1;
                            1u64
                        } else {
                            let v = e.counter;
                            e.counter = 0;
                            v
                        };
                        drop(e);
                        dst[..8].copy_from_slice(&val.to_le_bytes());
                        wake_poll_waiters();
                        return 8;
                    }
                }
                if (entry.flags & O_NONBLOCK) != 0 {
                    return -EAGAIN;
                }
                unsafe { sched_block_current() };
            }
        }
        FdKind::PipeRead => {
            let pid = entry.aux_id;
            let Some(plock) = PIPES.get_existing(pid) else { return -EBADF; };
            loop {
                unsafe { sched_prepare_block_current() };
                let mut wq_buf = [0i32; WAITQ_INLINE_CAP];
                let wq_res = {
                    let mut p = plock.lock();
                    if !p.used { return -EBADF; }
                    if p.len > 0 {
                        let take = p.len.min(dst.len());
                        for i in 0..take {
                            dst[i] = p.buf[p.tail];
                            p.tail = (p.tail + 1) % PIPE_BUF_SIZE;
                        }
                        p.len -= take;
                        p.waiters.remove(tid);
                        let (n, ov) = p.waiters.drain(&mut wq_buf);
                        Some((take, n, ov))
                    } else if p.writers == 0 {
                        p.waiters.remove(tid);
                        return 0;
                    } else if (entry.flags & O_NONBLOCK) != 0 {
                        p.waiters.remove(tid);
                        return -EAGAIN;
                    } else {
                        p.waiters.add(tid);
                        None
                    }
                };
                if let Some((take, n, ov)) = wq_res {
                    wake_waitqueue_batch(&wq_buf[..n], ov);
                    return take as i64;
                }
                unsafe { sched_block_current() };
            }
        }
        FdKind::PtyMaster => {
            let pid = entry.aux_id;
            let Some(plock) = PTYS.get_existing(pid) else { return -EBADF; };
            loop {
                set_poll_waiter(tid, true);
                unsafe { sched_prepare_block_current() };
                {
                    let mut p = plock.lock();
                    if !p.used { return -EBADF; }
                    if p.s2m_len > 0 {
                        let mut n = 0usize;
                        while n < dst.len() {
                            let Some(b) = p.pop_s2m() else { break };
                            dst[n] = b;
                            n += 1;
                        }
                        drop(p);
                        wake_poll_waiters();
                        return n as i64;
                    }
                }
                if (entry.flags & O_NONBLOCK) != 0 {
                    return -EAGAIN;
                }
                unsafe { sched_block_current() };
            }
        }
        FdKind::PtySlave => {
            let pid = entry.aux_id;
            let Some(plock) = PTYS.get_existing(pid) else { return -EBADF; };
            loop {
                set_poll_waiter(tid, true);
                unsafe { sched_prepare_block_current() };
                {
                    let mut p = plock.lock();
                    if !p.used { return -EBADF; }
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
                        drop(p);
                        wake_poll_waiters();
                        return n as i64;
                    }
                }
                if (entry.flags & O_NONBLOCK) != 0 {
                    return -EAGAIN;
                }
                unsafe { sched_block_current() };
            }
        }
        FdKind::MemFd => {
            let mid = entry.aux_id;
            let Some(mlock) = MEMFDS.get_existing(mid) else { return -EBADF; };
            let n = {
                let m = mlock.lock();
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
                n
            };
            if explicit_off.is_none() {
                if let Some(tlock) = TASKS.get_existing(tid) {
                    if let Some(slot) = tlock.lock().fd_get_mut(fd as usize) {
                        slot.offset += n;
                    }
                }
            }
            n as i64
        }
        FdKind::UnixSock => unix_sock_recv_bytes(entry.aux_id, (entry.flags & O_NONBLOCK) != 0, dst, tid),
        FdKind::Dir => -EISDIR,
        FdKind::File => {
            let n = {
                let mut io = EXT4_IO.lock();
                let Some(buf) = io.ensure_buf(FILE_IO_BUF) else { return -ENOMEM; };
                let path = path_str(&entry.path, entry.path_len);
                let total = ext4::ext4_read_file_to_buffer(path, buf);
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
                dst[..n].copy_from_slice(&buf[off..off + n]);
                n
            };
            if explicit_off.is_none() {
                if let Some(tlock) = TASKS.get_existing(tid) {
                    if let Some(slot) = tlock.lock().fd_get_mut(fd as usize) {
                        slot.offset += n;
                    }
                }
            }
            n as i64
        }
    }
}

pub(in crate::posix) fn sys_posix_write_at(fd: i64, buf_ptr: u64, count: u64, explicit_off: Option<usize>) -> i64 {
    if count == 0 {
        return 0;
    }
    if fd < 0 {
        return -EBADF;
    }
    copy_user_bytes_in(buf_ptr, count, |src| sys_posix_write_at_inner(fd, src, explicit_off))
        .unwrap_or(-EFAULT)
}

fn sys_posix_write_at_inner(fd: i64, src: &[u8], explicit_off: Option<usize>) -> i64 {
    if fd < 0 {
        return -EBADF;
    }

    let tid = current_tid();
    let entry = {
        let Some(tlock) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
        let mut t = tlock.lock();
        ensure_task_init(&mut t, tid);
        let Some(e) = t.fd_get(fd as usize) else { return -EBADF; };
        e
    };

    match entry.kind {
        FdKind::Empty | FdKind::Stdin | FdKind::Dir | FdKind::PipeRead => -EBADF,
        FdKind::DevNull | FdKind::DevZero | FdKind::DevUrandom => src.len() as i64,
        FdKind::Stdout | FdKind::Stderr => sys_write_inner(src),
        FdKind::PipeWrite => {
            let pid = entry.aux_id;
            let Some(plock) = PIPES.get_existing(pid) else { return -EBADF; };
            let mut written = 0usize;
            while written < src.len() {
                unsafe { sched_prepare_block_current() };
                let mut wq_buf = [0i32; WAITQ_INLINE_CAP];
                let (wq_len, wq_ov, done_ret) = {
                    let mut p = plock.lock();
                    if !p.used { return -EBADF; }
                    if p.readers == 0 {
                        p.waiters.remove(tid);
                        return if written > 0 { written as i64 } else { -EPIPE };
                    }
                    let before = written;
                    while written < src.len() && p.len < PIPE_BUF_SIZE {
                        let head = p.head;
                        p.buf[head] = src[written];
                        p.head = (head + 1) % PIPE_BUF_SIZE;
                        p.len += 1;
                        written += 1;
                    }
                    let (n, ov) = if written > before {
                        p.waiters.drain(&mut wq_buf)
                    } else {
                        (0, false)
                    };
                    if written == src.len() || (entry.flags & O_NONBLOCK) != 0 {
                        p.waiters.remove(tid);
                        (n, ov, Some(if written > 0 { written as i64 } else { -EAGAIN }))
                    } else {
                        p.waiters.add(tid);
                        (n, ov, None)
                    }
                };
                if wq_len > 0 || wq_ov {
                    wake_waitqueue_batch(&wq_buf[..wq_len], wq_ov);
                }
                if let Some(ret) = done_ret {
                    return ret;
                }
                unsafe { sched_block_current() };
            }
            written as i64
        }
        FdKind::EventFd => {
            let eid = entry.aux_id;
            if src.len() < 8 {
                return -EINVAL;
            }
            let val = u64::from_le_bytes([
                src[0], src[1], src[2], src[3], src[4], src[5], src[6], src[7],
            ]);
            if val == u64::MAX {
                return -EINVAL;
            }
            let Some(elock) = EVENTFDS.get_existing(eid) else { return -EBADF; };
            loop {
                {
                    let mut e = elock.lock();
                    if !e.used { return -EBADF; }
                    if let Some(next) = e.counter.checked_add(val) {
                        if next < u64::MAX {
                            e.counter = next;
                            drop(e);
                            wake_poll_waiters();
                            return 8;
                        }
                    }
                }
                if (entry.flags & O_NONBLOCK) != 0 {
                    return -EAGAIN;
                }
                unsafe { sched_block_current() };
            }
        }
        FdKind::PtyMaster => {
            let pid = entry.aux_id;
            let Some(plock) = PTYS.get_existing(pid) else { return -EBADF; };
            let n = {
                let mut p = plock.lock();
                if !p.used { return -EBADF; }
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
                n
            };
            if n > 0 {
                wake_poll_waiters();
            }
            n as i64
        }
        FdKind::PtySlave => {
            let pid = entry.aux_id;
            let Some(plock) = PTYS.get_existing(pid) else { return -EBADF; };
            let n = {
                let mut p = plock.lock();
                if !p.used { return -EBADF; }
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
                n
            };
            if n > 0 {
                wake_poll_waiters();
            }
            n as i64
        }
        FdKind::MemFd => {
            let mid = entry.aux_id;
            let off = explicit_off.unwrap_or(entry.offset);
            let need_end = off.saturating_add(src.len());
            if need_end > MEMFD_MAX_SIZE {
                return -EINVAL;
            }
            let r = memfd_ensure_cap(mid, need_end);
            if r < 0 {
                return r;
            }
            let Some(mlock) = MEMFDS.get_existing(mid) else { return -EBADF; };
            {
                let mut m = mlock.lock();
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
            }
            if explicit_off.is_none() {
                if let Some(tlock) = TASKS.get_existing(tid) {
                    if let Some(slot) = tlock.lock().fd_get_mut(fd as usize) {
                        slot.offset = off + src.len();
                    }
                }
            }
            src.len() as i64
        }
        FdKind::UnixSock => unix_sock_send_bytes(entry.aux_id, (entry.flags & O_NONBLOCK) != 0, src, tid),
        FdKind::File => {
            if (entry.flags & O_ACCMODE) == O_RDONLY {
                return -EBADF;
            }
            let off = explicit_off.unwrap_or(entry.offset);
            if off.saturating_add(src.len()) > FILE_IO_BUF {
                return -EINVAL;
            }
            {
                let mut io = EXT4_IO.lock();
                let Some(buf) = io.ensure_buf(FILE_IO_BUF) else { return -ENOMEM; };
                let path = path_str(&entry.path, entry.path_len);
                let prev = ext4::ext4_read_file_to_buffer(path, buf);
                let mut cur_len = if prev > 0 { prev as usize } else { 0 };
                if off > cur_len {
                    for i in cur_len..off {
                        buf[i] = 0;
                    }
                }
                buf[off..off + src.len()].copy_from_slice(src);
                if off + src.len() > cur_len {
                    cur_len = off + src.len();
                }
                let (dir, name) = ext4::ext4_split_path(path);
                let res = ext4::ext4_create_file(dir, name, ext4::EXT4_MODE_FILE, &buf[..cur_len]);
                if res < 0 {
                    return -EACCES;
                }
            }
            if explicit_off.is_none() {
                if let Some(tlock) = TASKS.get_existing(tid) {
                    if let Some(slot) = tlock.lock().fd_get_mut(fd as usize) {
                        slot.offset = off + src.len();
                    }
                }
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
    if !check_posix_unlink_perm(old_path) || !check_posix_perm(new_path, false, true) {
        return -EACCES;
    }
    if ext4::ext4_find_inode_by_path(new_path).is_some() && !check_posix_unlink_perm(new_path) {
        return -EACCES;
    }
    if ext4::ext4_is_dir(old_path) {
        return -EISDIR;
    }
    let old_meta = ext4::ext4_get_inode_meta(old_path);
    let file_mode = old_meta.map(|(_, m, _, _)| m).unwrap_or(ext4::EXT4_MODE_FILE);
    let mut io = EXT4_IO.lock();
    let Some(buf) = io.ensure_buf(FILE_IO_BUF) else { return -ENOMEM; };
    let n = ext4::ext4_read_file_to_buffer(old_path, buf);
    if n < 0 {
        return -ENOENT;
    }
    let (dir, name) = ext4::ext4_split_path(new_path);
    if ext4::ext4_create_file(dir, name, file_mode, &buf[..n as usize]) < 0 {
        return -EIO;
    }
    if let Some((_, m, u, g)) = old_meta {
        let _ = ext4::ext4_set_inode_meta(new_path, Some(m), Some(u), Some(g));
    }
    let _ = ext4::ext4_remove(old_path);
    0
}

pub(in crate::posix) fn sys_posix_dup_common(oldfd: i64, min_fd: usize, cloexec: bool) -> i64 {
    if oldfd < 0 {
        return -EBADF;
    }
    let tid = current_tid();
    let mut ent = {
        let Some(tlock) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
        let mut t = tlock.lock();
        ensure_task_init(&mut t, tid);
        let Some(e) = t.fd_get(oldfd as usize) else { return -EBADF; };
        if e.kind == FdKind::Empty {
            return -EBADF;
        }
        e
    };
    retain_fd_entry(&ent);
    ent.fd_flags = if cloexec { FD_CLOEXEC } else { 0 };
    let Some(tlock) = TASKS.get_existing(tid) else {
        release_fd_entry(ent);
        return -EBADF;
    };
    let mut t = tlock.lock();
    let Some(nfd) = alloc_fd_in_task(&mut t, min_fd) else {
        drop(t);
        release_fd_entry(ent);
        return -EMFILE;
    };
    if let Some(slot) = t.fd_get_mut(nfd) {
        *slot = ent;
    }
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
        if !copy_bytes_to_user(buf_ptr, &exe[..copy_len]) {
            return -EFAULT;
        }
        return copy_len as i64;
    }
    -EINVAL
}

pub(in crate::posix) fn memfd_ensure_cap(mid: usize, need: usize) -> i64 {
    if need > MEMFD_MAX_SIZE {
        return -EINVAL;
    }
    let Some(mlock) = MEMFDS.get_existing(mid) else { return -EBADF; };
    let cur_cap = {
        let m = mlock.lock();
        if !m.used {
            return -EBADF;
        }
        m.cap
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

    let mut m = mlock.lock();
    if !m.used {
        drop(m);
        unsafe { free(raw) };
        return -EBADF;
    }
    if new_cap <= m.cap {
        drop(m);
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
    drop(m);
    if old_raw != 0 {
        unsafe { free(old_raw as *mut u8) };
    }
    0
}

pub(in crate::posix) fn sys_posix_memfd_create(_name_ptr: u64, flags: u64) -> i64 {
    let tid = current_tid();
    let Some(mid) = MEMFDS.alloc_slot(
        |m| m.used,
        |m| {
            *m = MemFdState {
                used: true,
                refs: 1,
                raw_ptr: 0,
                aligned_ptr: 0,
                size: 0,
                cap: 0,
            };
        },
    ) else {
        return -EMFILE;
    };

    let mut ent = FdEntry::empty();
    ent.kind = FdKind::MemFd;
    ent.flags = O_RDWR;
    ent.fd_flags = if (flags & 1) != 0 { FD_CLOEXEC } else { 0 };
    ent.aux_id = mid;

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

pub(in crate::posix) fn sys_posix_ftruncate(fd: i64, length: i64) -> i64 {
    if fd < 0 {
        return -EBADF;
    }
    if length < 0 || (length as usize) > MEMFD_MAX_SIZE {
        return -EINVAL;
    }
    let tid = current_tid();
    let ent = {
        let Some(tlock) = TASKS.get_or_alloc(tid) else { return -ENOMEM; };
        let mut t = tlock.lock();
        ensure_task_init(&mut t, tid);
        t.fd_get(fd as usize).unwrap_or(FdEntry::empty())
    };
    if ent.kind == FdKind::MemFd {
        let len_u = length as usize;
        if len_u > 0 {
            let r = memfd_ensure_cap(ent.aux_id, len_u);
            if r < 0 {
                return r;
            }
        }
        if let Some(mlock) = MEMFDS.get_existing(ent.aux_id) {
            let mut m = mlock.lock();
            if m.used {
                m.size = len_u;
                return 0;
            }
        }
        return -EBADF;
    }
    0
}
