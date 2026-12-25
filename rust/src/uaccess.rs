use core::marker::PhantomData;
use core::mem::size_of;
use core::sync::atomic::{AtomicU8, Ordering};

use core::ffi::c_void;
use crate::ffi::{
    copy_from_user_safe, copy_to_user_safe, free, malloc, user_ptr_ok, user_ptr_ok_write,
};

pub(crate) const PAGE_SIZE: usize = 4096;
pub(crate) const USER_ADDR_LIMIT: u64 = 0x0000_8000_0000_0000;

const CR4_SMAP: u64 = 1 << 21;
static SMAP_STATE: AtomicU8 = AtomicU8::new(0); // 0 хз, 1 выкл, 2 вкл

#[inline]
pub(crate) fn is_user_range(uptr: u64, len: u64) -> bool {
    if len == 0 {
        return true;
    }
    uptr != 0
        && uptr < USER_ADDR_LIMIT
        && len <= USER_ADDR_LIMIT - uptr
}

#[inline]
pub(crate) fn smap_supported() -> bool {
    let st = SMAP_STATE.load(Ordering::Relaxed);
    if st != 0 {
        return st == 2;
    }
    let cr4: u64;
    unsafe {
        core::arch::asm!("mov {}, cr4", out(reg) cr4, options(nomem, nostack));
    }
    let on = (cr4 & CR4_SMAP) != 0;
    SMAP_STATE.store(if on { 2 } else { 1 }, Ordering::Relaxed);
    on
}

pub(crate) struct SmapGuard {
    active: bool,
}

impl SmapGuard {
    #[inline]
    pub(crate) fn new() -> Self {
        let active = smap_supported();
        if active {
            unsafe {
                core::arch::asm!("stac", options(nomem, nostack));
            }
        }
        Self { active }
    }
}

impl Drop for SmapGuard {
    #[inline]
    fn drop(&mut self) {
        if self.active {
            unsafe {
                core::arch::asm!("clac", options(nomem, nostack));
            }
        }
    }
}

/// Типизированный указатель на структуру в пространстве пользователя (только чтение).
#[repr(transparent)]
#[derive(Copy, Clone)]
pub(crate) struct UserPtr<T: Copy> {
    addr: u64,
    _marker: PhantomData<T>,
}

impl<T: Copy> UserPtr<T> {
    #[inline]
    pub(crate) fn new(addr: u64) -> Option<Self> {
        let sz = size_of::<T>() as u64;
        if !is_user_range(addr, sz) || addr == 0 {
            return None;
        }
        if unsafe { user_ptr_ok(addr, sz) } == 0 {
            return None;
        }
        Some(Self { addr, _marker: PhantomData })
    }

    #[inline]
    pub(crate) fn read(self) -> T {
        let _smap = SmapGuard::new();
        unsafe { core::ptr::read_unaligned(self.addr as *const T) }
    }
}

/// Типизированный указатель на структуру в пространстве пользователя (запись).
#[repr(transparent)]
#[derive(Copy, Clone)]
pub(crate) struct UserMutPtr<T: Copy> {
    addr: u64,
    _marker: PhantomData<T>,
}

impl<T: Copy> UserMutPtr<T> {
    #[inline]
    pub(crate) fn new(addr: u64) -> Option<Self> {
        let sz = size_of::<T>() as u64;
        if !is_user_range(addr, sz) || addr == 0 {
            return None;
        }
        if unsafe { user_ptr_ok_write(addr, sz) } == 0 {
            return None;
        }
        Some(Self { addr, _marker: PhantomData })
    }

    #[inline]
    pub(crate) fn write(self, val: &T) {
        let _smap = SmapGuard::new();
        unsafe { core::ptr::write_unaligned(self.addr as *mut T, *val) };
    }
}

#[inline]
pub(crate) fn copy_from_user<T: Copy>(uptr: u64) -> Option<T> {
    Some(UserPtr::<T>::new(uptr)?.read())
}

#[inline]
pub(crate) fn write_to_user<T: Copy>(uptr: u64, val: &T) -> bool {
    let Some(ptr) = UserMutPtr::<T>::new(uptr) else {
        return false;
    };
    ptr.write(val);
    true
}

pub(crate) fn copy_bytes_to_user(uptr: u64, src: &[u8]) -> bool {
    if src.is_empty() {
        return true;
    }
    let len = src.len() as u64;
    if !is_user_range(uptr, len) {
        return false;
    }
    unsafe { copy_to_user_safe(uptr, src.as_ptr() as *const c_void, len) == 0 }
}

pub(crate) fn copy_bytes_from_user(uptr: u64, dst: &mut [u8]) -> bool {
    if dst.is_empty() {
        return true;
    }
    let len = dst.len() as u64;
    if !is_user_range(uptr, len) {
        return false;
    }
    unsafe { copy_from_user_safe(dst.as_mut_ptr() as *mut c_void, uptr, len) == 0 }
}

pub(crate) const USER_BOUNCE_STACK_LEN: usize = 4096;

#[inline]
pub(crate) fn user_range_readable(uptr: u64, len: u64) -> bool {
    if len == 0 {
        return true;
    }
    is_user_range(uptr, len) && unsafe { user_ptr_ok(uptr, len) } != 0
}

#[inline]
pub(crate) fn user_range_writable(uptr: u64, len: u64) -> bool {
    if len == 0 {
        return true;
    }
    is_user_range(uptr, len) && unsafe { user_ptr_ok_write(uptr, len) } != 0
}

/// RAII bounce-буфер в памяти ядра для безопасного копирования из/в user-space.
pub(crate) struct KernelBuf {
    ptr: *mut u8,
    len: usize,
}

impl KernelBuf {
    pub(crate) fn new_zeroed(len: usize) -> Option<Self> {
        if len == 0 {
            return Some(Self {
                ptr: core::ptr::NonNull::dangling().as_ptr(),
                len: 0,
            });
        }
        let ptr = unsafe { malloc(len) };
        if ptr.is_null() {
            return None;
        }
        unsafe { core::ptr::write_bytes(ptr, 0, len) };
        Some(Self { ptr, len })
    }

    #[inline]
    pub(crate) fn as_slice(&self) -> &[u8] {
        if self.len == 0 {
            &[]
        } else {
            unsafe { core::slice::from_raw_parts(self.ptr, self.len) }
        }
    }

    #[inline]
    pub(crate) fn as_mut_slice(&mut self) -> &mut [u8] {
        if self.len == 0 {
            &mut []
        } else {
            unsafe { core::slice::from_raw_parts_mut(self.ptr, self.len) }
        }
    }
}

impl Drop for KernelBuf {
    fn drop(&mut self) {
        if self.len != 0 {
            unsafe { free(self.ptr) };
        }
    }
}

/// Копирует `len` байт из user-space в bounce-буфер ядра и передаёт замыканию
/// исключительно срез памяти ядра (без живых ссылок на память user-space).
pub(crate) fn copy_user_bytes_in<R>(
    uptr: u64,
    len: u64,
    f: impl FnOnce(&[u8]) -> R,
) -> Option<R> {
    if len == 0 {
        return Some(f(&[]));
    }
    let len_usize = usize::try_from(len).ok()?;
    if !is_user_range(uptr, len) {
        return None;
    }
    if len_usize <= USER_BOUNCE_STACK_LEN {
        let mut sbuf = [0u8; USER_BOUNCE_STACK_LEN];
        let dst = &mut sbuf[..len_usize];
        if !copy_bytes_from_user(uptr, dst) {
            return None;
        }
        Some(f(dst))
    } else {
        let mut kbuf = KernelBuf::new_zeroed(len_usize)?;
        if !copy_bytes_from_user(uptr, kbuf.as_mut_slice()) {
            return None;
        }
        Some(f(kbuf.as_slice()))
    }
}

/// Читаем C-строку из юзерспейса постранично (лочим по одной странице за раз).
pub(crate) fn copy_user_cstr<'a>(uptr: u64, dst: &'a mut [u8]) -> Option<&'a str> {
    if uptr == 0 || uptr >= USER_ADDR_LIMIT || dst.is_empty() {
        return None;
    }
    let max = dst.len() - 1;
    let mut i = 0usize;
    while i < max {
        let addr = uptr.checked_add(i as u64)?;
        if addr >= USER_ADDR_LIMIT {
            return None;
        }
        let page_rem = PAGE_SIZE - ((addr as usize) & (PAGE_SIZE - 1));
        let limit_rem = USER_ADDR_LIMIT - addr;
        let chunk = (max - i)
            .min(page_rem)
            .min(usize::try_from(limit_rem).unwrap_or(usize::MAX));
        if chunk == 0 {
            return None;
        }
        if unsafe { copy_from_user_safe(dst[i..].as_mut_ptr() as *mut c_void, addr, chunk as u64) } != 0 {
            return None;
        }
        if let Some(pos) = dst[i..i + chunk].iter().position(|&b| b == 0) {
            return core::str::from_utf8(&dst[..i + pos]).ok();
        }
        i += chunk;
    }
    None
}

pub(crate) fn copy_user_cstr_truncate(uptr: u64, dst: &mut [u8]) -> usize {
    if uptr == 0 || uptr >= USER_ADDR_LIMIT || dst.is_empty() {
        return 0;
    }
    let max = dst.len() - 1;
    let mut len = 0usize;
    while len < max {
        let Some(addr) = uptr.checked_add(len as u64) else {
            break;
        };
        if addr >= USER_ADDR_LIMIT {
            break;
        }
        let page_rem = PAGE_SIZE - ((addr as usize) & (PAGE_SIZE - 1));
        let limit_rem = USER_ADDR_LIMIT - addr;
        let chunk = (max - len)
            .min(page_rem)
            .min(usize::try_from(limit_rem).unwrap_or(usize::MAX));
        if chunk == 0 {
            break;
        }
        if unsafe { copy_from_user_safe(dst[len..].as_mut_ptr() as *mut c_void, addr, chunk as u64) } != 0 {
            break;
        }
        if let Some(pos) = dst[len..len + chunk].iter().position(|&b| b == 0) {
            return len + pos;
        }
        len += chunk;
    }
    dst[len] = 0;
    len
}

pub(crate) struct PageAlignedAlloc {
    raw: *mut u8,
    aligned: usize,
    size: usize,
}

impl PageAlignedAlloc {
    pub(crate) fn new_zeroed(size: usize) -> Option<Self> {
        let sz = size.checked_next_multiple_of(PAGE_SIZE)?;
        let total = sz.checked_add(PAGE_SIZE)?;
        let raw = unsafe { malloc(total) };
        if raw.is_null() {
            return None;
        }
        let aligned = ((raw as usize) + PAGE_SIZE - 1) & !(PAGE_SIZE - 1);
        unsafe { core::ptr::write_bytes(aligned as *mut u8, 0, sz) };
        Some(Self { raw, aligned, size: sz })
    }

    #[inline]
    pub(crate) fn into_raw_parts(self) -> (*mut u8, usize, usize) {
        let parts = (self.raw, self.aligned, self.size);
        core::mem::forget(self);
        parts
    }
}

impl Drop for PageAlignedAlloc {
    fn drop(&mut self) {
        if !self.raw.is_null() {
            unsafe { free(self.raw) };
        }
    }
}

#[inline]
pub(crate) fn alloc_page_aligned_zeroed(size: usize) -> Option<(*mut u8, usize, usize)> {
    PageAlignedAlloc::new_zeroed(size).map(PageAlignedAlloc::into_raw_parts)
}
