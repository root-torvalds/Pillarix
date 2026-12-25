use core::cell::UnsafeCell;
use core::ops::{Deref, DerefMut};
use core::sync::atomic::{AtomicBool, Ordering};

const RFLAGS_IF: u64 = 1 << 9;

/// IRQ-безопасный спинлок: сохраняет и восстанавливает флаг прерываний CPU вокруг критической секции.
pub struct IrqSpinlock<T> {
    locked: AtomicBool,
    data: UnsafeCell<T>,
}

unsafe impl<T: Send> Sync for IrqSpinlock<T> {}
unsafe impl<T: Send> Send for IrqSpinlock<T> {}

pub struct IrqSpinlockGuard<'a, T> {
    lock: &'a IrqSpinlock<T>,
    rflags: u64,
}

impl<T> IrqSpinlock<T> {
    pub const fn new(data: T) -> Self {
        Self {
            locked: AtomicBool::new(false),
            data: UnsafeCell::new(data),
        }
    }

    #[inline]
    pub fn lock(&self) -> IrqSpinlockGuard<'_, T> {
        let rflags: u64;
        unsafe {
            // pushfq/pop работают со стеком, а cli меняет RFLAGS.IF,
            // поэтому нельзя указывать nomem и preserves_flags:
            // без options(...) блок также служит барьером для LLVM.
            core::arch::asm!(
                "pushfq",
                "pop {}",
                "cli",
                out(reg) rflags
            );
        }
        while self
            .locked
            .compare_exchange_weak(false, true, Ordering::Acquire, Ordering::Relaxed)
            .is_err()
        {
            core::hint::spin_loop();
        }
        IrqSpinlockGuard { lock: self, rflags }
    }
}

impl<T> Deref for IrqSpinlockGuard<'_, T> {
    type Target = T;

    #[inline]
    fn deref(&self) -> &T {
        unsafe { &*self.lock.data.get() }
    }
}

impl<T> DerefMut for IrqSpinlockGuard<'_, T> {
    #[inline]
    fn deref_mut(&mut self) -> &mut T {
        unsafe { &mut *self.lock.data.get() }
    }
}

impl<T> Drop for IrqSpinlockGuard<'_, T> {
    #[inline]
    fn drop(&mut self) {
        self.lock.locked.store(false, Ordering::Release);
        if (self.rflags & RFLAGS_IF) != 0 {
            unsafe {
                core::arch::asm!("sti", options(nostack));
            }
        }
    }
}
