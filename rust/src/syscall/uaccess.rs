use core::mem::size_of;

use crate::ffi::{malloc, user_ptr_ok};

pub(crate) const PAGE_SIZE: usize = 4096;

pub(crate) fn copy_from_user<T: Copy>(uptr: u64) -> Option<T> {
    if uptr == 0 || unsafe { user_ptr_ok(uptr, size_of::<T>() as u64) == 0 } {
        return None;
    }
    Some(unsafe { core::ptr::read_unaligned(uptr as *const T) })
}

pub(crate) fn write_to_user<T: Copy>(uptr: u64, val: &T) -> bool {
    if uptr == 0 || unsafe { user_ptr_ok(uptr, size_of::<T>() as u64) == 0 } {
        return false;
    }
    unsafe {
        core::ptr::write_unaligned(uptr as *mut T, *val);
    }
    true
}

pub(crate) fn user_bytes_slice<'a>(uptr: u64, len: u64) -> Option<&'a [u8]> {
    if len == 0 {
        return Some(&[]);
    }
    if uptr == 0 || unsafe { user_ptr_ok(uptr, len) == 0 } {
        return None;
    }
    let len_usize = usize::try_from(len).ok()?;
    Some(unsafe { core::slice::from_raw_parts(uptr as *const u8, len_usize) })
}

pub(crate) fn user_bytes_slice_mut<'a>(uptr: u64, len: u64) -> Option<&'a mut [u8]> {
    if len == 0 {
        return Some(&mut []);
    }
    if uptr == 0 || unsafe { user_ptr_ok(uptr, len) == 0 } {
        return None;
    }
    let len_usize = usize::try_from(len).ok()?;
    Some(unsafe { core::slice::from_raw_parts_mut(uptr as *mut u8, len_usize) })
}

pub(crate) fn copy_user_cstr<'a>(uptr: u64, dst: &'a mut [u8]) -> Option<&'a str> {
    if uptr == 0 || dst.is_empty() {
        return None;
    }
    let max = dst.len() - 1;
    let mut i = 0usize;
    while i < max {
        let addr = uptr.checked_add(i as u64)?;
        if unsafe { user_ptr_ok(addr, 1) == 0 } {
            return None;
        }
        let b = unsafe { *(addr as *const u8) };
        dst[i] = b;
        if b == 0 {
            return core::str::from_utf8(&dst[..i]).ok();
        }
        i += 1;
    }
    None
}

pub(crate) fn copy_user_cstr_truncate(uptr: u64, dst: &mut [u8]) -> usize {
    if uptr == 0 || dst.is_empty() {
        return 0;
    }
    let max = dst.len() - 1;
    let mut len = 0usize;
    while len < max {
        let Some(addr) = uptr.checked_add(len as u64) else {
            break;
        };
        if unsafe { user_ptr_ok(addr, 1) == 0 } {
            break;
        }
        let b = unsafe { *(addr as *const u8) };
        dst[len] = b;
        if b == 0 {
            return len;
        }
        len += 1;
    }
    dst[len] = 0;
    len
}

/// Allocates `size` bytes rounded up to `PAGE_SIZE`, returning `(raw_ptr, aligned_addr, aligned_size)`.
pub(crate) fn alloc_page_aligned_zeroed(size: usize) -> Option<(*mut u8, usize, usize)> {
    let sz = (size + PAGE_SIZE - 1) & !(PAGE_SIZE - 1);
    let raw = unsafe { malloc(sz + PAGE_SIZE) };
    if raw.is_null() {
        return None;
    }
    let aligned = ((raw as usize) + PAGE_SIZE - 1) & !(PAGE_SIZE - 1);
    unsafe { core::ptr::write_bytes(aligned as *mut u8, 0, sz) };
    Some((raw, aligned, sz))
}
