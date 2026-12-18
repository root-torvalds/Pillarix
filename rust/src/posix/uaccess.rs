pub(in crate::posix) use crate::uaccess::{
    copy_bytes_to_user, copy_from_user as read_user, copy_user_cstr as read_user_cstr,
    with_user_bytes, with_user_bytes_mut, write_to_user as write_user, SmapGuard,
};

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
