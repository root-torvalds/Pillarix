use core::mem::size_of;
use crate::ffi::user_ptr_ok;

pub(in crate::posix) fn read_user<T: Copy>(uptr: u64) -> Option<T> {
    if uptr == 0 || unsafe { user_ptr_ok(uptr, size_of::<T>() as u64) } == 0 {
        return None;
    }
    Some(unsafe { core::ptr::read_unaligned(uptr as *const T) })
}

pub(in crate::posix) fn write_user<T: Copy>(uptr: u64, val: &T) -> bool {
    if uptr == 0 || unsafe { user_ptr_ok(uptr, size_of::<T>() as u64) } == 0 {
        return false;
    }
    unsafe { core::ptr::write_unaligned(uptr as *mut T, *val) };
    true
}

pub(in crate::posix) fn user_slice<'a>(uptr: u64, len: u64) -> Option<&'a [u8]> {
    if len == 0 {
        return Some(&[]);
    }
    if uptr == 0 || unsafe { user_ptr_ok(uptr, len) } == 0 {
        return None;
    }
    Some(unsafe { core::slice::from_raw_parts(uptr as *const u8, len as usize) })
}

pub(in crate::posix) fn user_slice_mut<'a>(uptr: u64, len: u64) -> Option<&'a mut [u8]> {
    if len == 0 {
        return Some(&mut []);
    }
    if uptr == 0 || unsafe { user_ptr_ok(uptr, len) } == 0 {
        return None;
    }
    Some(unsafe { core::slice::from_raw_parts_mut(uptr as *mut u8, len as usize) })
}

pub(in crate::posix) fn read_user_cstr<'a>(uptr: u64, dst: &'a mut [u8]) -> Option<&'a str> {
    if uptr == 0 || dst.is_empty() {
        return None;
    }
    let max = dst.len() - 1;
    let mut i = 0usize;
    while i < max {
        let addr = uptr.checked_add(i as u64)?;
        if unsafe { user_ptr_ok(addr, 1) } == 0 {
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


pub(in crate::posix) fn dbg_putc(b: u8) {
    unsafe {
        core::arch::asm!("out dx, al", in("dx") 0x3F8u16, in("al") b, options(nomem, nostack));
    }
}
pub(in crate::posix) fn dbg_str(s: &str) {
    for &b in s.as_bytes() {
        dbg_putc(b);
    }
}
pub(in crate::posix) fn dbg_hex(v: u64) {
    const H: &[u8; 16] = b"0123456789ABCDEF";
    dbg_str("0x");
    let mut started = false;
    let mut sh = 60i32;
    while sh >= 0 {
        let d = ((v >> sh) & 0xF) as usize;
        if d != 0 || started || sh == 0 {
            started = true;
            dbg_putc(H[d]);
        }
        sh -= 4;
    }
}

