use core::mem::{size_of, zeroed};
use core::ptr;
use core::sync::atomic::{AtomicU64, Ordering};
use crate::ffi::{free, malloc, realloc, sched_wake_task};
use crate::sync::IrqSpinlock;

/// Расширяемый вектор в куче для `#[no_std]` без `extern crate alloc`.
pub(in crate::posix) struct DynVec<T: Copy> {
    ptr: *mut T,
    len: usize,
    cap: usize,
}

unsafe impl<T: Copy + Send> Send for DynVec<T> {}
unsafe impl<T: Copy + Send> Sync for DynVec<T> {}

impl<T: Copy> DynVec<T> {
    pub(in crate::posix) const fn new() -> Self {
        Self {
            ptr: ptr::null_mut(),
            len: 0,
            cap: 0,
        }
    }

    #[inline]
    pub(in crate::posix) fn len(&self) -> usize {
        self.len
    }

    #[inline]
    pub(in crate::posix) fn is_empty(&self) -> bool {
        self.len == 0
    }

    pub(in crate::posix) fn ensure_len(&mut self, target_len: usize, fill: T) -> bool {
        if target_len <= self.len {
            return true;
        }
        if !self.reserve(target_len) {
            return false;
        }
        for i in self.len..target_len {
            unsafe { ptr::write(self.ptr.add(i), fill) };
        }
        self.len = target_len;
        true
    }

    pub(in crate::posix) fn reserve(&mut self, min_cap: usize) -> bool {
        if min_cap <= self.cap {
            return true;
        }
        let mut new_cap = if self.cap == 0 { 32 } else { self.cap * 2 };
        while new_cap < min_cap {
            new_cap = new_cap.saturating_mul(2);
        }
        let bytes = match new_cap.checked_mul(size_of::<T>()) {
            Some(b) if b > 0 => b,
            _ => return false,
        };
        let new_ptr = if self.ptr.is_null() {
            unsafe { malloc(bytes) as *mut T }
        } else {
            unsafe { realloc(self.ptr as *mut u8, bytes) as *mut T }
        };
        if new_ptr.is_null() {
            return false;
        }
        self.ptr = new_ptr;
        self.cap = new_cap;
        true
    }

    pub(in crate::posix) fn push(&mut self, val: T) -> bool {
        if !self.reserve(self.len + 1) {
            return false;
        }
        unsafe { ptr::write(self.ptr.add(self.len), val) };
        self.len += 1;
        true
    }

    pub(in crate::posix) fn clear(&mut self) {
        self.len = 0;
    }

    #[inline]
    pub(in crate::posix) fn get(&self, idx: usize) -> Option<&T> {
        if idx < self.len && !self.ptr.is_null() {
            Some(unsafe { &*self.ptr.add(idx) })
        } else {
            None
        }
    }

    #[inline]
    pub(in crate::posix) fn get_mut(&mut self, idx: usize) -> Option<&mut T> {
        if idx < self.len && !self.ptr.is_null() {
            Some(unsafe { &mut *self.ptr.add(idx) })
        } else {
            None
        }
    }

    pub(in crate::posix) fn as_slice(&self) -> &[T] {
        if self.len == 0 || self.ptr.is_null() {
            &[]
        } else {
            unsafe { core::slice::from_raw_parts(self.ptr, self.len) }
        }
    }

    pub(in crate::posix) fn as_mut_slice(&mut self) -> &mut [T] {
        if self.len == 0 || self.ptr.is_null() {
            &mut []
        } else {
            unsafe { core::slice::from_raw_parts_mut(self.ptr, self.len) }
        }
    }

    pub(in crate::posix) fn free_mem(&mut self) {
        if !self.ptr.is_null() {
            unsafe { free(self.ptr as *mut u8) };
            self.ptr = ptr::null_mut();
        }
        self.len = 0;
        self.cap = 0;
    }
}

/// Двухуровневая чанковая арена с независимой блокировкой слотов (`IrqSpinlock<T>`).
/// Чанки выделяются лениво по требованию и никогда не перемещаются, поэтому возврат `&'static IrqSpinlock<T>`
/// позволяет сразу отпустить блокировку каталога перед захватом целевого слота.
pub(in crate::posix) const ARENA_CHUNK_SIZE: usize = 64;
pub(in crate::posix) const ARENA_MAX_CHUNKS: usize = 256; // до 16 384 слотов
pub(in crate::posix) const ARENA_MAX_SLOTS: usize = ARENA_CHUNK_SIZE * ARENA_MAX_CHUNKS;

struct ChunkDir<T> {
    chunks: [*mut IrqSpinlock<T>; ARENA_MAX_CHUNKS],
    allocated_slots: usize,
}

unsafe impl<T: Send> Send for ChunkDir<T> {}
unsafe impl<T: Send> Sync for ChunkDir<T> {}

pub(in crate::posix) struct SlotArena<T: 'static> {
    dir: IrqSpinlock<ChunkDir<T>>,
    init_in_place: fn(&mut T),
}

impl<T: Send + 'static> SlotArena<T> {
    pub(in crate::posix) const fn new(init_in_place: fn(&mut T)) -> Self {
        Self {
            dir: IrqSpinlock::new(ChunkDir {
                chunks: [ptr::null_mut(); ARENA_MAX_CHUNKS],
                allocated_slots: 0,
            }),
            init_in_place,
        }
    }

    fn alloc_chunk(&self) -> *mut IrqSpinlock<T> {
        let bytes = ARENA_CHUNK_SIZE * size_of::<IrqSpinlock<T>>();
        let raw = unsafe { malloc(bytes) as *mut IrqSpinlock<T> };
        if raw.is_null() {
            return ptr::null_mut();
        }
        unsafe { ptr::write_bytes(raw as *mut u8, 0, bytes) };
        for i in 0..ARENA_CHUNK_SIZE {
            unsafe {
                let mut g = (*raw.add(i)).lock();
                (self.init_in_place)(&mut *g);
            }
        }
        raw
    }

    /// Гарантирует существование слота `idx` и возвращает `'static` ссылку на его блокировку.
    pub(in crate::posix) fn get_or_alloc(&self, idx: usize) -> Option<&'static IrqSpinlock<T>> {
        if idx >= ARENA_MAX_SLOTS {
            return None;
        }
        let chunk_idx = idx / ARENA_CHUNK_SIZE;
        let in_chunk = idx % ARENA_CHUNK_SIZE;
        let mut d = self.dir.lock();
        if d.chunks[chunk_idx].is_null() {
            let chunk = self.alloc_chunk();
            if chunk.is_null() {
                return None;
            }
            d.chunks[chunk_idx] = chunk;
            let end = (chunk_idx + 1) * ARENA_CHUNK_SIZE;
            if end > d.allocated_slots {
                d.allocated_slots = end;
            }
        }
        let ptr = unsafe { d.chunks[chunk_idx].add(in_chunk) };
        Some(unsafe { &*ptr })
    }

    /// Returns a `'static` reference to slot `idx` if its chunk has already been allocated.
    pub(in crate::posix) fn get_existing(&self, idx: usize) -> Option<&'static IrqSpinlock<T>> {
        if idx >= ARENA_MAX_SLOTS {
            return None;
        }
        let chunk_idx = idx / ARENA_CHUNK_SIZE;
        let in_chunk = idx % ARENA_CHUNK_SIZE;
        let d = self.dir.lock();
        let base = d.chunks[chunk_idx];
        if base.is_null() {
            return None;
        }
        Some(unsafe { &*base.add(in_chunk) })
    }

    pub(in crate::posix) fn allocated_len(&self) -> usize {
        self.dir.lock().allocated_slots
    }

    /// Allocates a free slot using `is_used` and initializes it with `init_slot`.
    /// Grows by another chunk automatically if all existing slots are occupied.
    pub(in crate::posix) fn alloc_slot<F, I>(&self, is_used: F, init_slot: I) -> Option<usize>
    where
        F: Fn(&T) -> bool,
        I: FnOnce(&mut T),
    {
        let cur_len = self.allocated_len();
        for idx in 0..cur_len {
            if let Some(lock) = self.get_existing(idx) {
                let mut guard = lock.lock();
                if !is_used(&*guard) {
                    init_slot(&mut *guard);
                    return Some(idx);
                }
            }
        }
        // Grow by one chunk
        let new_idx = cur_len;
        if let Some(lock) = self.get_or_alloc(new_idx) {
            let mut guard = lock.lock();
            if !is_used(&*guard) {
                init_slot(&mut *guard);
                return Some(new_idx);
            }
        }
        None
    }
}

/// Striped futex queues (64 buckets hashed by uaddr) so futex wait/wake on different addresses
/// never contend across CPU cores.
pub(in crate::posix) const FUTEX_BUCKETS: usize = 64;

#[derive(Copy, Clone)]
pub(in crate::posix) struct FutexEntry {
    pub(in crate::posix) tid: usize,
    pub(in crate::posix) uaddr: u64,
}

pub(in crate::posix) struct FutexBucket {
    waiters: DynVec<FutexEntry>,
}

impl FutexBucket {
    pub(in crate::posix) const fn new() -> Self {
        Self {
            waiters: DynVec::new(),
        }
    }
}

pub(in crate::posix) static FUTEX_QUEUES: [IrqSpinlock<FutexBucket>; FUTEX_BUCKETS] =
    [const { IrqSpinlock::new(FutexBucket::new()) }; FUTEX_BUCKETS];

#[inline]
pub(in crate::posix) fn futex_bucket_idx(uaddr: u64) -> usize {
    ((uaddr >> 2) as usize) % FUTEX_BUCKETS
}

pub(in crate::posix) fn futex_register_waiter(tid: usize, uaddr: u64) {
    let b = futex_bucket_idx(uaddr);
    let mut bucket = FUTEX_QUEUES[b].lock();
    for e in bucket.waiters.as_mut_slice().iter_mut() {
        if e.tid == tid {
            e.uaddr = uaddr;
            return;
        }
    }
    let _ = bucket.waiters.push(FutexEntry { tid, uaddr });
}

pub(in crate::posix) fn futex_unregister_waiter(tid: usize, uaddr: u64) {
    let b = futex_bucket_idx(uaddr);
    let mut bucket = FUTEX_QUEUES[b].lock();
    let len = bucket.waiters.len();
    let slice = bucket.waiters.as_mut_slice();
    let mut i = 0;
    while i < len {
        if slice[i].tid == tid {
            slice[i] = slice[len - 1];
            bucket.waiters.len = len - 1;
            return;
        }
        i += 1;
    }
}

pub(in crate::posix) fn futex_is_waiting(tid: usize, uaddr: u64) -> bool {
    let b = futex_bucket_idx(uaddr);
    let bucket = FUTEX_QUEUES[b].lock();
    for e in bucket.waiters.as_slice().iter() {
        if e.tid == tid && e.uaddr == uaddr {
            return true;
        }
    }
    false
}

pub(in crate::posix) fn futex_cleanup_tid(tid: usize) {
    for b in 0..FUTEX_BUCKETS {
        let mut bucket = FUTEX_QUEUES[b].lock();
        let mut len = bucket.waiters.len();
        let mut i = 0;
        while i < len {
            if bucket.waiters.as_slice()[i].tid == tid {
                let last = bucket.waiters.as_slice()[len - 1];
                bucket.waiters.as_mut_slice()[i] = last;
                bucket.waiters.len = len - 1;
                len -= 1;
            } else {
                i += 1;
            }
        }
    }
}

pub(in crate::posix) fn futex_wake_addr(uaddr: u64, max_wake: usize) -> i64 {
    let b = futex_bucket_idx(uaddr);
    let mut woken = 0usize;
    let mut bucket = FUTEX_QUEUES[b].lock();
    let mut len = bucket.waiters.len();
    let mut i = 0;
    while i < len && woken < max_wake {
        let ent = bucket.waiters.as_slice()[i];
        if ent.uaddr == uaddr {
            let last = bucket.waiters.as_slice()[len - 1];
            bucket.waiters.as_mut_slice()[i] = last;
            bucket.waiters.len = len - 1;
            len -= 1;
            if unsafe { sched_wake_task(ent.tid as i32) } != 0 {
                woken += 1;
            }
        } else {
            i += 1;
        }
    }
    woken as i64
}

/// Poll waiter list (protected by its own tiny lock, independent of tasks/sockets/pipes).
pub(in crate::posix) struct PollWaiterSet {
    tids: DynVec<usize>,
}

pub(in crate::posix) static POLL_WAITERS: IrqSpinlock<PollWaiterSet> =
    IrqSpinlock::new(PollWaiterSet { tids: DynVec::new() });

pub(in crate::posix) fn set_poll_waiter(tid: usize, waiting: bool) {
    let mut pw = POLL_WAITERS.lock();
    let len = pw.tids.len();
    if waiting {
        for &t in pw.tids.as_slice() {
            if t == tid {
                return;
            }
        }
        let _ = pw.tids.push(tid);
    } else {
        for i in 0..len {
            if pw.tids.as_slice()[i] == tid {
                let last = pw.tids.as_slice()[len - 1];
                pw.tids.as_mut_slice()[i] = last;
                pw.tids.len = len - 1;
                return;
            }
        }
    }
}

pub(in crate::posix) fn wake_poll_waiters() {
    let mut pw = POLL_WAITERS.lock();
    let n = pw.tids.len();
    for i in 0..n {
        let tid = pw.tids.as_slice()[i];
        let _ = unsafe { sched_wake_task(tid as i32) };
    }
    pw.tids.clear();
}

/// Dedicated Ext4 I/O scratch state so disk reads/writes don't block other POSIX syscalls.
pub(in crate::posix) struct Ext4IoState {
    io_buf: *mut u8,
    io_cap: usize,
    pub(in crate::posix) dir_items: [crate::ext4::types::Ext4DirItem; 64],
}

unsafe impl Send for Ext4IoState {}
unsafe impl Sync for Ext4IoState {}

impl Ext4IoState {
    pub(in crate::posix) fn ensure_buf(&mut self, size: usize) -> Option<&mut [u8]> {
        if self.io_buf.is_null() || self.io_cap < size {
            let new_ptr = if self.io_buf.is_null() {
                unsafe { malloc(size) }
            } else {
                unsafe { realloc(self.io_buf, size) }
            };
            if new_ptr.is_null() {
                return None;
            }
            self.io_buf = new_ptr;
            self.io_cap = size;
        }
        Some(unsafe { core::slice::from_raw_parts_mut(self.io_buf, size) })
    }
}

pub(in crate::posix) static EXT4_IO: IrqSpinlock<Ext4IoState> = IrqSpinlock::new(Ext4IoState {
    io_buf: ptr::null_mut(),
    io_cap: 0,
    dir_items: [crate::ext4::types::Ext4DirItem {
        name: [0; 256],
        file_type: 0,
    }; 64],
});

/// Lock-free генератор xorshift64* для getrandom().
static RNG_SEED: AtomicU64 = AtomicU64::new(0x9E37_79B9_7F4A_7C15);

pub(in crate::posix) fn next_random_u64() -> u64 {
    let mut cur = RNG_SEED.load(Ordering::Relaxed);
    loop {
        let mut x = cur;
        x ^= x >> 12;
        x ^= x << 25;
        x ^= x >> 27;
        match RNG_SEED.compare_exchange_weak(cur, x, Ordering::Relaxed, Ordering::Relaxed) {
            Ok(_) => return x.wrapping_mul(0x2545_F491_4F6C_DD1D),
            Err(actual) => cur = actual,
        }
    }
}

#[allow(dead_code)]
pub(in crate::posix) fn zeroed_copy<T: Copy>() -> T {
    unsafe { zeroed() }
}
