use core::ffi::c_void;

use super::types::Ext4DirItem;
use super::{
    ext4_cat as rs_cat, ext4_create_dir as rs_create_dir, ext4_create_file as rs_create_file,
    ext4_find_inode_by_path as rs_find_inode, ext4_is_dir as rs_is_dir,
    ext4_list_dir as rs_list_dir, ext4_ls as rs_ls, ext4_read_file_to_buffer as rs_read_file,
    ext4_remove as rs_remove, ext4_split_path as rs_split_path,
    EXT4_MAX_FILE_SIZE,
};

unsafe fn cstr_to_str<'a>(ptr: *const u8) -> Option<&'a str> {
    if ptr.is_null() {
        return None;
    }
    let mut len = 0usize;
    while len < 4096 && unsafe { *ptr.add(len) } != 0 {
        len += 1;
    }
    let bytes = unsafe { core::slice::from_raw_parts(ptr, len) };
    core::str::from_utf8(bytes).ok()
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ext4_create_file(
    path: *const u8,
    name: *const u8,
    mode: u16,
    data: *const c_void,
    data_size: u32,
) -> i32 {
    let Some(path_s) = (unsafe { cstr_to_str(path) }) else {
        return -1;
    };
    let Some(name_s) = (unsafe { cstr_to_str(name) }) else {
        return -15;
    };

    let slice = if data.is_null() {
        &[]
    } else if data_size > 0 {
        unsafe { core::slice::from_raw_parts(data as *const u8, data_size as usize) }
    } else {
        let p = data as *const u8;
        let mut len = 0usize;
        while len < EXT4_MAX_FILE_SIZE && unsafe { *p.add(len) } != 0 {
            len += 1;
        }
        unsafe { core::slice::from_raw_parts(p, len) }
    };

    rs_create_file(path_s, name_s, mode, slice)
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ext4_find_inode_by_path(path: *const u8) -> u32 {
    let Some(path_s) = (unsafe { cstr_to_str(path) }) else {
        return 0;
    };
    rs_find_inode(path_s).unwrap_or(0)
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ext4_ls(path: *const u8, x: i32, y: i32) -> i32 {
    let Some(path_s) = (unsafe { cstr_to_str(path) }) else {
        return 1;
    };
    rs_ls(path_s, x, y)
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ext4_cat(path: *const u8, x: i32, y: i32) -> i32 {
    let Some(path_s) = (unsafe { cstr_to_str(path) }) else {
        return 1;
    };
    rs_cat(path_s, x, y)
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ext4_split_path(full_path: *const u8, dir_out: *mut u8, name_out: *mut u8) {
    if dir_out.is_null() || name_out.is_null() {
        return;
    }
    let path_s = unsafe { cstr_to_str(full_path) }.unwrap_or("");
    let (dir, name) = rs_split_path(path_s);

    let db = dir.as_bytes();
    let dlen = db.len().min(299);
    unsafe {
        core::ptr::copy_nonoverlapping(db.as_ptr(), dir_out, dlen);
        *dir_out.add(dlen) = 0;
    }

    let nb = name.as_bytes();
    let nlen = nb.len().min(255);
    unsafe {
        core::ptr::copy_nonoverlapping(nb.as_ptr(), name_out, nlen);
        *name_out.add(nlen) = 0;
    }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ext4_read_file_to_buffer(
    path: *const u8,
    buf: *mut c_void,
    max_size: u32,
) -> i32 {
    if buf.is_null() {
        return -2;
    }
    let Some(path_s) = (unsafe { cstr_to_str(path) }) else {
        return -1;
    };
    let out = unsafe { core::slice::from_raw_parts_mut(buf as *mut u8, max_size as usize) };
    rs_read_file(path_s, out)
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ext4_is_dir(path: *const u8) -> bool {
    let Some(path_s) = (unsafe { cstr_to_str(path) }) else {
        return false;
    };
    rs_is_dir(path_s)
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ext4_create_dir(path: *const u8, name: *const u8) -> i32 {
    let Some(path_s) = (unsafe { cstr_to_str(path) }) else {
        return -1;
    };
    let Some(name_s) = (unsafe { cstr_to_str(name) }) else {
        return -15;
    };
    rs_create_dir(path_s, name_s)
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ext4_list_dir(
    path: *const u8,
    out: *mut Ext4DirItem,
    max_items: u32,
) -> i32 {
    if out.is_null() {
        return -2;
    }
    let Some(path_s) = (unsafe { cstr_to_str(path) }) else {
        return -1;
    };
    let slice = unsafe { core::slice::from_raw_parts_mut(out, max_items as usize) };
    rs_list_dir(path_s, slice)
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn ext4_remove(path: *const u8) -> i32 {
    let Some(path_s) = (unsafe { cstr_to_str(path) }) else {
        return -15;
    };
    rs_remove(path_s)
}
