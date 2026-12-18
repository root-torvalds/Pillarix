#![no_std]
#![allow(clippy::missing_safety_doc)]

use core::panic::PanicInfo;

pub mod ext4;
pub mod ffi;
pub mod posix;
pub mod svc;
pub mod sync;
pub mod syscall;
pub mod uaccess;

#[unsafe(no_mangle)]
pub unsafe extern "C" fn memcmp(s1: *const u8, s2: *const u8, n: usize) -> i32 {
    for i in 0..n {
        let (a, b) = unsafe { (*s1.add(i), *s2.add(i)) };
        if a != b {
            return (a as i32) - (b as i32);
        }
    }
    0
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn memmove(dst: *mut u8, src: *const u8, n: usize) -> *mut u8 {
    // Volatile-доступы не дают LLVM свернуть этот цикл обратно в рекурсивный вызов memmove.
    if (dst as usize) < (src as usize) {
        for i in 0..n {
            unsafe {
                core::ptr::write_volatile(dst.add(i), core::ptr::read_volatile(src.add(i)));
            }
        }
    } else if (dst as usize) > (src as usize) {
        let mut i = n;
        while i > 0 {
            i -= 1;
            unsafe {
                core::ptr::write_volatile(dst.add(i), core::ptr::read_volatile(src.add(i)));
            }
        }
    }
    dst
}

#[panic_handler]
fn panic(_info: &PanicInfo) -> ! {
    loop {
        unsafe {
            core::arch::asm!("cli; hlt", options(nomem, nostack));
        }
    }
}
