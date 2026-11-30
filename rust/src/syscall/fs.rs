use core::mem::size_of;

use crate::ext4;
use crate::ext4::types::Ext4DirItem;
use crate::ffi::{px_spawn, px_wait, user_ptr_ok};

use super::uaccess::{copy_user_cstr, user_bytes_slice, user_bytes_slice_mut};

pub(crate) fn fs_read(path_ptr: u64, buf_ptr: u64, len: u64) -> i64 {
    let mut path_buf = [0u8; 300];
    let Some(path) = copy_user_cstr(path_ptr, &mut path_buf) else {
        return -1;
    };
    let Some(out) = user_bytes_slice_mut(buf_ptr, len) else {
        return -1;
    };
    ext4::ext4_read_file_to_buffer(path, out) as i64
}

pub(crate) fn fs_write(path_ptr: u64, data_ptr: u64, len: u64) -> i64 {
    let mut path_buf = [0u8; 300];
    let Some(path) = copy_user_cstr(path_ptr, &mut path_buf) else {
        return -1;
    };
    let Some(data) = user_bytes_slice(data_ptr, len) else {
        return -1;
    };
    let (dir, name) = ext4::ext4_split_path(path);
    ext4::ext4_create_file(dir, name, ext4::EXT4_MODE_FILE, data) as i64
}

pub(crate) fn fs_mkdir(path_ptr: u64) -> i64 {
    let mut path_buf = [0u8; 300];
    let Some(path) = copy_user_cstr(path_ptr, &mut path_buf) else {
        return -1;
    };
    let (dir, name) = ext4::ext4_split_path(path);
    ext4::ext4_create_dir(dir, name) as i64
}

pub(crate) fn fs_is_dir(path_ptr: u64) -> i64 {
    let mut path_buf = [0u8; 300];
    let Some(path) = copy_user_cstr(path_ptr, &mut path_buf) else {
        return -1;
    };
    i64::from(ext4::ext4_is_dir(path))
}

pub(crate) fn fs_list(path_ptr: u64, out_ptr: u64, max_items: u64) -> i64 {
    let mut path_buf = [0u8; 300];
    let Some(path) = copy_user_cstr(path_ptr, &mut path_buf) else {
        return -1;
    };
    if max_items > 256 {
        return -1;
    }
    let Some(total_bytes) = max_items.checked_mul(size_of::<Ext4DirItem>() as u64) else {
        return -1;
    };
    if total_bytes > 0 && (out_ptr == 0 || unsafe { user_ptr_ok(out_ptr, total_bytes) == 0 }) {
        return -1;
    }
    let out = unsafe {
        core::slice::from_raw_parts_mut(out_ptr as *mut Ext4DirItem, max_items as usize)
    };
    ext4::ext4_list_dir(path, out) as i64
}

pub(crate) fn fs_mkfs() -> i64 {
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
    let Some(path) = copy_user_cstr(path_ptr, &mut path_buf) else {
        return -1;
    };
    ext4::ext4_remove(path) as i64
}
