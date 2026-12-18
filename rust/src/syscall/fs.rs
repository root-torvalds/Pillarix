use core::mem::size_of;

use crate::ext4;
use crate::ext4::types::Ext4DirItem;
use crate::ffi::{px_spawn, px_wait, user_ptr_ok_write};
use crate::posix::{current_gid, current_is_root, current_uid};

use super::uaccess::{
    copy_bytes_from_user, copy_bytes_to_user, copy_user_cstr, SmapGuard,
};

fn check_perm_bits(mode: u16, fuid: u16, fgid: u16, want_r: bool, want_w: bool) -> bool {
    if current_is_root() {
        return true;
    }
    let uid = current_uid() as u16;
    let gid = current_gid() as u16;
    let shift = if uid == fuid {
        6
    } else if gid == fgid {
        3
    } else {
        0
    };
    let perms = (mode >> shift) & 0o7;
    if want_r && (perms & 0o4) == 0 {
        return false;
    }
    if want_w && (perms & 0o2) == 0 {
        return false;
    }
    true
}

fn normalize_abs_path<'a>(raw: &str, out: &'a mut [u8; 300]) -> &'a str {
    let bytes = raw.as_bytes();
    let mut segs: [(usize, usize); 32] = [(0, 0); 32];
    let mut depth = 0usize;
    let mut i = 0usize;
    while i < bytes.len() {
        while i < bytes.len() && bytes[i] == b'/' {
            i += 1;
        }
        if i >= bytes.len() {
            break;
        }
        let start = i;
        while i < bytes.len() && bytes[i] != b'/' {
            i += 1;
        }
        let seg = &bytes[start..i];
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
        return "/";
    }
    let mut o = 0usize;
    for d in 0..depth {
        if o + 1 < out.len() {
            out[o] = b'/';
            o += 1;
        }
        let (s, e) = segs[d];
        for k in s..e {
            if o + 1 < out.len() {
                out[o] = bytes[k];
                o += 1;
            }
        }
    }
    out[o] = 0;
    core::str::from_utf8(&out[..o]).unwrap_or("/")
}

fn check_parent_exec(path: &str) -> bool {
    let bytes = path.as_bytes();
    let mut cur = [0u8; 300];
    let mut i = 1usize;
    while i < bytes.len() {
        if bytes[i] == b'/' {
            let prefix_len = i.min(cur.len() - 1);
            cur[..prefix_len].copy_from_slice(&bytes[..prefix_len]);
            cur[prefix_len] = 0;
            if let Ok(p) = core::str::from_utf8(&cur[..prefix_len]) {
                let Some((_, mode, uid, gid)) = ext4::ext4_get_inode_meta(p) else {
                    return false;
                };
                let cuid = current_uid() as u16;
                let cgid = current_gid() as u16;
                let shift = if cuid == uid { 6 } else if cgid == gid { 3 } else { 0 };
                if ((mode >> shift) & 0o1) == 0 {
                    return false;
                }
            }
        }
        i += 1;
    }
    true
}

fn check_path_perm(path: &str, want_r: bool, want_w: bool) -> bool {
    if current_is_root() {
        return true;
    }
    if !check_parent_exec(path) {
        return false;
    }
    if let Some((_, mode, fuid, fgid)) = ext4::ext4_get_inode_meta(path) {
        return check_perm_bits(mode, fuid, fgid, want_r, want_w);
    }
    if want_w {
        let (dir, _) = ext4::ext4_split_path(path);
        if let Some((_, dmode, duid, dgid)) = ext4::ext4_get_inode_meta(dir) {
            return check_perm_bits(dmode, duid, dgid, false, true);
        }
    }
    false
}

pub(crate) fn fs_read(path_ptr: u64, buf_ptr: u64, len: u64) -> i64 {
    let mut path_buf = [0u8; 300];
    let Some(raw_path) = copy_user_cstr(path_ptr, &mut path_buf) else {
        return -1;
    };
    let mut norm_buf = [0u8; 300];
    let path = normalize_abs_path(raw_path, &mut norm_buf);
    if !check_path_perm(path, true, false) {
        return -1;
    }
    if len == 0 {
        return 0;
    }
    let Ok(len_usize) = usize::try_from(len) else {
        return -1;
    };
    if buf_ptr == 0 || unsafe { user_ptr_ok_write(buf_ptr, len) == 0 } {
        return -1;
    }
    let cap = len_usize.min(ext4::EXT4_MAX_FILE_SIZE);
    let raw = unsafe { crate::ffi::malloc(cap) };
    if raw.is_null() {
        return -1;
    }
    let kbuf = unsafe { core::slice::from_raw_parts_mut(raw, cap) };
    let n = ext4::ext4_read_file_to_buffer(path, kbuf);
    if n > 0 {
        if !copy_bytes_to_user(buf_ptr, &kbuf[..n as usize]) {
            unsafe { crate::ffi::free(raw) };
            return -1;
        }
    }
    unsafe { crate::ffi::free(raw) };
    n as i64
}

pub(crate) fn fs_write(path_ptr: u64, data_ptr: u64, len: u64) -> i64 {
    let mut path_buf = [0u8; 300];
    let Some(raw_path) = copy_user_cstr(path_ptr, &mut path_buf) else {
        return -1;
    };
    let mut norm_buf = [0u8; 300];
    let path = normalize_abs_path(raw_path, &mut norm_buf);
    if !check_path_perm(path, false, true) {
        return -1;
    }
    let Ok(len_usize) = usize::try_from(len) else {
        return -1;
    };
    if len_usize > ext4::EXT4_MAX_FILE_SIZE {
        return -1;
    }
    let existed = ext4::ext4_find_inode_by_path(path).is_some();
    let mode = if path == "/etc/users.db" {
        ext4::EXT4_MODE_FILE_PRIVATE
    } else {
        ext4::EXT4_MODE_FILE
    };
    let (dir, name) = ext4::ext4_split_path(path);
    let r = if len_usize == 0 {
        ext4::ext4_create_file(dir, name, mode, &[])
    } else {
        let raw = unsafe { crate::ffi::malloc(len_usize) };
        if raw.is_null() {
            return -1;
        }
        let kbuf = unsafe { core::slice::from_raw_parts_mut(raw, len_usize) };
        if !copy_bytes_from_user(data_ptr, kbuf) {
            unsafe { crate::ffi::free(raw) };
            return -1;
        }
        let res = ext4::ext4_create_file(dir, name, mode, kbuf);
        unsafe { crate::ffi::free(raw) };
        res
    };
    if r >= 0 && !existed {
        let uid = current_uid() as u16;
        let gid = current_gid() as u16;
        let _ = ext4::ext4_set_inode_meta(path, Some(mode), Some(uid), Some(gid));
    }
    r as i64
}

pub(crate) fn fs_mkdir(path_ptr: u64) -> i64 {
    let mut path_buf = [0u8; 300];
    let Some(raw_path) = copy_user_cstr(path_ptr, &mut path_buf) else {
        return -1;
    };
    let mut norm_buf = [0u8; 300];
    let path = normalize_abs_path(raw_path, &mut norm_buf);
    if !check_path_perm(path, false, true) {
        return -1;
    }
    let (dir, name) = ext4::ext4_split_path(path);
    let r = ext4::ext4_create_dir(dir, name);
    if r == 0 {
        let uid = current_uid() as u16;
        let gid = current_gid() as u16;
        let _ = ext4::ext4_set_inode_meta(path, None, Some(uid), Some(gid));
    }
    r as i64
}

pub(crate) fn fs_is_dir(path_ptr: u64) -> i64 {
    let mut path_buf = [0u8; 300];
    let Some(raw_path) = copy_user_cstr(path_ptr, &mut path_buf) else {
        return -1;
    };
    let mut norm_buf = [0u8; 300];
    let path = normalize_abs_path(raw_path, &mut norm_buf);
    i64::from(ext4::ext4_is_dir(path))
}

pub(crate) fn fs_list(path_ptr: u64, out_ptr: u64, max_items: u64) -> i64 {
    let mut path_buf = [0u8; 300];
    let Some(raw_path) = copy_user_cstr(path_ptr, &mut path_buf) else {
        return -1;
    };
    let mut norm_buf = [0u8; 300];
    let path = normalize_abs_path(raw_path, &mut norm_buf);
    if !check_path_perm(path, true, false) {
        return -1;
    }
    if max_items == 0 {
        return 0;
    }
    if max_items > 256 {
        return -1;
    }
    let Some(total_bytes) = max_items.checked_mul(size_of::<Ext4DirItem>() as u64) else {
        return -1;
    };
    if !crate::uaccess::is_user_range(out_ptr, total_bytes)
        || unsafe { user_ptr_ok_write(out_ptr, total_bytes) == 0 }
    {
        return -1;
    }
    let _smap = SmapGuard::new();
    let out = unsafe {
        core::slice::from_raw_parts_mut(out_ptr as *mut Ext4DirItem, max_items as usize)
    };
    ext4::ext4_list_dir(path, out) as i64
}

pub(crate) fn fs_mkfs() -> i64 {
    if !current_is_root() {
        return -1;
    }
    let tid = unsafe { px_spawn(b"/apps/core/mkfs.ext4\0".as_ptr()) };
    if tid >= 0 {
        return unsafe { px_wait(tid) as i64 };
    }
    let tid_fallback = unsafe { px_spawn(b"/drivers/mkfs_ext4\0".as_ptr()) };
    if tid_fallback >= 0 {
        unsafe { px_wait(tid_fallback) as i64 }
    } else {
        -2
    }
}

pub(crate) fn fs_remove(path_ptr: u64) -> i64 {
    let mut path_buf = [0u8; 300];
    let Some(raw_path) = copy_user_cstr(path_ptr, &mut path_buf) else {
        return -1;
    };
    let mut norm_buf = [0u8; 300];
    let path = normalize_abs_path(raw_path, &mut norm_buf);
    let (dir, _) = ext4::ext4_split_path(path);
    if !check_path_perm(dir, false, true) {
        return -1;
    }
    if !current_is_root() {
        if let Some((_, dmode, duid, _)) = ext4::ext4_get_inode_meta(dir) {
            if (dmode & 0o1000) != 0 {
                if let Some((_, _, fuid, _)) = ext4::ext4_get_inode_meta(path) {
                    let uid = current_uid() as u16;
                    if uid != duid && uid != fuid {
                        return -1;
                    }
                }
            }
        }
    }
    ext4::ext4_remove(path) as i64
}
