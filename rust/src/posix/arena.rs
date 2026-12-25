use core::mem::{size_of, zeroed};
use core::ptr;
use crate::ffi::{free, malloc, realloc, sched_wake_task, user_ptr_ok, vm_virt_to_phys};
use crate::sync::IrqSpinlock;

/// Growable vec without `alloc`.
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

/// Chunked arena with per-slot locks; chunks never move so callers can drop the dir lock first.
pub(in crate::posix) const ARENA_CHUNK_SIZE: usize = 64;
pub(in crate::posix) const ARENA_MAX_CHUNKS: usize = 256; // max 16384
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

    /// Allocate chunk outside `self.dir.lock()` (no malloc under cli).
    pub(in crate::posix) fn get_or_alloc(&self, idx: usize) -> Option<&'static IrqSpinlock<T>> {
        if idx >= ARENA_MAX_SLOTS {
            return None;
        }
        let chunk_idx = idx / ARENA_CHUNK_SIZE;
        let in_chunk = idx % ARENA_CHUNK_SIZE;
        {
            let d = self.dir.lock();
            let base = d.chunks[chunk_idx];
            if !base.is_null() {
                return Some(unsafe { &*base.add(in_chunk) });
            }
        }
        let new_chunk = self.alloc_chunk();
        if new_chunk.is_null() {
            return None;
        }
        let mut chosen = new_chunk;
        let mut raced = false;
        {
            let mut d = self.dir.lock();
            if d.chunks[chunk_idx].is_null() {
                d.chunks[chunk_idx] = new_chunk;
                let end = (chunk_idx + 1) * ARENA_CHUNK_SIZE;
                if end > d.allocated_slots {
                    d.allocated_slots = end;
                }
            } else {
                chosen = d.chunks[chunk_idx];
                raced = true;
            }
        }
        if raced {
            unsafe { free(new_chunk as *mut u8) };
        }
        Some(unsafe { &*chosen.add(in_chunk) })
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

/// Striped futex queues (64 buckets hashed by FutexKey) so futex wait/wake on different keys
/// never contend across CPU cores.
pub(in crate::posix) const FUTEX_BUCKETS: usize = 64;

/// Ключ futex:
/// - `Private`: привязан к (tgid, uaddr) для FUTEX_PRIVATE_FLAG.
/// - `Shared`: привязан к физическому адресу страницы + смещению для разделяемой памяти.
#[derive(Copy, Clone, Eq, PartialEq)]
pub(in crate::posix) enum FutexKey {
    Private { tgid: usize, uaddr: u64 },
    Shared { phys: u64 },
}

#[derive(Copy, Clone)]
pub(in crate::posix) struct FutexEntry {
    pub(in crate::posix) tid: usize,
    pub(in crate::posix) key: FutexKey,
}

/// Совпадает с `MAX_TASKS` в `system/kernel/kernel/sched.h`.
pub(in crate::posix) const MAX_TASKS: usize = 128;

impl FutexEntry {
    pub(in crate::posix) const fn empty() -> Self {
        Self {
            tid: 0,
            key: FutexKey::Private { tgid: 0, uaddr: 0 },
        }
    }
}

/// Фиксированный предвыделенный буфер ожидающих на `MAX_TASKS` (ноль аллокаций под `IrqSpinlock`).
pub(in crate::posix) struct FutexBucket {
    waiters: [FutexEntry; MAX_TASKS],
    len: usize,
}

impl FutexBucket {
    pub(in crate::posix) const fn new() -> Self {
        Self {
            waiters: [FutexEntry::empty(); MAX_TASKS],
            len: 0,
        }
    }
}

pub(in crate::posix) static FUTEX_QUEUES: [IrqSpinlock<FutexBucket>; FUTEX_BUCKETS] =
    [const { IrqSpinlock::new(FutexBucket::new()) }; FUTEX_BUCKETS];

#[inline]
pub(in crate::posix) fn futex_resolve_key(
    uaddr: u64,
    tgid: usize,
    is_private: bool,
) -> Option<FutexKey> {
    if uaddr == 0 || (uaddr & 3) != 0 {
        return None;
    }
    if is_private {
        Some(FutexKey::Private { tgid, uaddr })
    } else {
        if unsafe { user_ptr_ok(uaddr, 4) } == 0 {
            return None;
        }
        let phys = unsafe { vm_virt_to_phys(uaddr) };
        if phys == 0 {
            None
        } else {
            Some(FutexKey::Shared { phys })
        }
    }
}

#[inline]
pub(in crate::posix) fn futex_bucket_idx(key: FutexKey) -> usize {
    let h = match key {
        FutexKey::Private { tgid, uaddr } => {
            ((uaddr >> 2) as usize) ^ tgid.wrapping_mul(0x9e37_79b1)
        }
        FutexKey::Shared { phys } => ((phys >> 2) as usize) ^ 0x517c_c1b7,
    };
    h % FUTEX_BUCKETS
}

pub(in crate::posix) fn futex_register_waiter(tid: usize, key: FutexKey) -> Result<(), i64> {
    let b = futex_bucket_idx(key);
    let mut bucket = FUTEX_QUEUES[b].lock();
    let len = bucket.len;
    for e in bucket.waiters[..len].iter_mut() {
        if e.tid == tid {
            e.key = key;
            return Ok(());
        }
    }
    if len >= MAX_TASKS {
        return Err(-crate::posix::constants::ENOMEM);
    }
    bucket.waiters[len] = FutexEntry { tid, key };
    bucket.len = len + 1;
    Ok(())
}

pub(in crate::posix) fn futex_unregister_waiter(tid: usize, key: FutexKey) {
    let b = futex_bucket_idx(key);
    let mut bucket = FUTEX_QUEUES[b].lock();
    let len = bucket.len;
    let mut i = 0;
    while i < len {
        if bucket.waiters[i].tid == tid {
            bucket.waiters[i] = bucket.waiters[len - 1];
            bucket.len = len - 1;
            return;
        }
        i += 1;
    }
}

pub(in crate::posix) fn futex_is_waiting(tid: usize, key: FutexKey) -> bool {
    let b = futex_bucket_idx(key);
    let bucket = FUTEX_QUEUES[b].lock();
    let len = bucket.len;
    for e in bucket.waiters[..len].iter() {
        if e.tid == tid && e.key == key {
            return true;
        }
    }
    false
}

pub(in crate::posix) fn futex_cleanup_tid(tid: usize) {
    for b in 0..FUTEX_BUCKETS {
        let mut bucket = FUTEX_QUEUES[b].lock();
        let mut len = bucket.len;
        let mut i = 0;
        while i < len {
            if bucket.waiters[i].tid == tid {
                let last = bucket.waiters[len - 1];
                bucket.waiters[i] = last;
                len -= 1;
                bucket.len = len;
            } else {
                i += 1;
            }
        }
    }
}

const FUTEX_WAKE_BATCH: usize = 64;

pub(in crate::posix) fn futex_wake_key(key: FutexKey, max_wake: usize) -> i64 {
    let b = futex_bucket_idx(key);
    let mut woken = 0usize;
    let mut remaining = max_wake;

    // Снимаем ожидающих батчами и вызываем sched_wake_task уже после отпускания
    // FUTEX_QUEUES[b].lock(), чтобы соблюдать строгий порядок блокировок (task_table_lock / runqueue_lock > futex_bucket_lock).
    while remaining > 0 {
        let mut batch = [0i32; FUTEX_WAKE_BATCH];
        let mut batch_len = 0usize;
        let limit = remaining.min(FUTEX_WAKE_BATCH);
        {
            let mut bucket = FUTEX_QUEUES[b].lock();
            let mut len = bucket.len;
            let mut i = 0;
            while i < len && batch_len < limit {
                let ent = bucket.waiters[i];
                if ent.key == key {
                    let last = bucket.waiters[len - 1];
                    bucket.waiters[i] = last;
                    len -= 1;
                    bucket.len = len;
                    batch[batch_len] = ent.tid as i32;
                    batch_len += 1;
                } else {
                    i += 1;
                }
            }
        }
        if batch_len == 0 {
            break;
        }
        remaining -= batch_len;
        for &tid in &batch[..batch_len] {
            if unsafe { sched_wake_task(tid) } != 0 {
                woken += 1;
            }
        }
        if batch_len < limit {
            break;
        }
    }
    woken as i64
}

pub(in crate::posix) fn futex_requeue_key(
    key: FutexKey,
    key2: FutexKey,
    max_wake: usize,
    max_requeue: usize,
) -> i64 {
    let b1 = futex_bucket_idx(key);
    let b2 = futex_bucket_idx(key2);
    let mut woken = 0usize;
    let mut requeued = 0usize;
    let mut remaining_wake = max_wake;
    let mut remaining_requeue = max_requeue;

    loop {
        let mut batch = [0i32; FUTEX_WAKE_BATCH];
        let mut batch_len = 0usize;
        let wake_limit = remaining_wake.min(FUTEX_WAKE_BATCH);
        let mut need_more_wake_pass = false;

        if b1 == b2 {
            let mut bucket = FUTEX_QUEUES[b1].lock();
            let mut len = bucket.len;
            let mut i = 0;
            while i < len {
                let ent = bucket.waiters[i];
                if ent.key == key {
                    if batch_len < wake_limit {
                        let last = bucket.waiters[len - 1];
                        bucket.waiters[i] = last;
                        len -= 1;
                        bucket.len = len;
                        batch[batch_len] = ent.tid as i32;
                        batch_len += 1;
                        continue;
                    } else if remaining_wake > wake_limit {
                        need_more_wake_pass = true;
                        break;
                    } else if remaining_requeue > 0 {
                        bucket.waiters[i].key = key2;
                        requeued += 1;
                        remaining_requeue -= 1;
                    }
                }
                i += 1;
            }
        } else {
            let (mut g1, mut g2) = if b1 < b2 {
                (FUTEX_QUEUES[b1].lock(), FUTEX_QUEUES[b2].lock())
            } else {
                let g2 = FUTEX_QUEUES[b2].lock();
                let g1 = FUTEX_QUEUES[b1].lock();
                (g1, g2)
            };
            let mut len = g1.len;
            let mut i = 0;
            while i < len {
                let ent = g1.waiters[i];
                if ent.key == key {
                    if batch_len < wake_limit {
                        let last = g1.waiters[len - 1];
                        g1.waiters[i] = last;
                        len -= 1;
                        g1.len = len;
                        batch[batch_len] = ent.tid as i32;
                        batch_len += 1;
                        continue;
                    } else if remaining_wake > wake_limit {
                        need_more_wake_pass = true;
                        break;
                    } else if remaining_requeue > 0 && g2.len < MAX_TASKS {
                        let last = g1.waiters[len - 1];
                        g1.waiters[i] = last;
                        len -= 1;
                        g1.len = len;
                        let dst_len = g2.len;
                        g2.waiters[dst_len] = FutexEntry { tid: ent.tid, key: key2 };
                        g2.len = dst_len + 1;
                        requeued += 1;
                        remaining_requeue -= 1;
                        continue;
                    }
                }
                i += 1;
            }
        }

        remaining_wake -= batch_len;
        for &tid in &batch[..batch_len] {
            if unsafe { sched_wake_task(tid) } != 0 {
                woken += 1;
            }
        }

        if !need_more_wake_pass {
            break;
        }
    }

    (woken + requeued) as i64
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

pub(in crate::posix) const WAITQ_INLINE_CAP: usize = 16;

/// Фиксированная очередь ожидания для PipeChan / UnixSock (zero-alloc, Copy).
/// При переполнении свыше 16 ожидающих выставляет флаг `overflow` и при пробуждении
/// дополнительно будит глобальный список POLL_WAITERS.
#[derive(Copy, Clone)]
pub(in crate::posix) struct WaitQueue {
    tids: [i32; WAITQ_INLINE_CAP],
    len: u8,
    overflow: bool,
}

impl WaitQueue {
    pub(in crate::posix) const fn new() -> Self {
        Self {
            tids: [0; WAITQ_INLINE_CAP],
            len: 0,
            overflow: false,
        }
    }

    pub(in crate::posix) fn add(&mut self, tid: usize) {
        let t = tid as i32;
        let n = self.len as usize;
        for i in 0..n {
            if self.tids[i] == t {
                return;
            }
        }
        if n < WAITQ_INLINE_CAP {
            self.tids[n] = t;
            self.len = (n + 1) as u8;
        } else {
            self.overflow = true;
        }
    }

    pub(in crate::posix) fn remove(&mut self, tid: usize) {
        let t = tid as i32;
        let n = self.len as usize;
        for i in 0..n {
            if self.tids[i] == t {
                self.tids[i] = self.tids[n - 1];
                self.len = (n - 1) as u8;
                return;
            }
        }
    }

    /// Извлекает ожидающих в буфер на стеке, чтобы вызвать `sched_wake_task` вне блокировки объекта.
    pub(in crate::posix) fn drain(&mut self, out: &mut [i32; WAITQ_INLINE_CAP]) -> (usize, bool) {
        let n = self.len as usize;
        for i in 0..n {
            out[i] = self.tids[i];
        }
        let ov = self.overflow;
        self.len = 0;
        self.overflow = false;
        (n, ov)
    }
}

pub(in crate::posix) fn wake_waitqueue_batch(batch: &[i32], overflow: bool) {
    for &tid in batch {
        let _ = unsafe { sched_wake_task(tid) };
    }
    if overflow {
        wake_poll_waiters();
    }
}

pub(in crate::posix) fn wake_poll_waiters() {
    const BATCH: usize = 64;
    loop {
        let mut batch = [0i32; BATCH];
        let mut batch_len = 0usize;
        {
            let mut pw = POLL_WAITERS.lock();
            while batch_len < BATCH && pw.tids.len() > 0 {
                let last_idx = pw.tids.len() - 1;
                batch[batch_len] = pw.tids.as_slice()[last_idx] as i32;
                pw.tids.len = last_idx;
                batch_len += 1;
            }
        }
        if batch_len == 0 {
            break;
        }
        // Wake outside POLL_WAITERS lock.
        for &tid in &batch[..batch_len] {
            let _ = unsafe { sched_wake_task(tid) };
        }
        if batch_len < BATCH {
            break;
        }
    }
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

/// ChaCha20 CSPRNG seeded from RDSEED/RDRAND/RDTSC.
struct ChaChaRng {
    inited: bool,
    key: [u32; 8],
    counter: u64,
}

static CSPRNG: IrqSpinlock<ChaChaRng> = IrqSpinlock::new(ChaChaRng {
    inited: false,
    key: [0; 8],
    counter: 0,
});

#[inline]
unsafe fn cpuid(leaf: u32, subleaf: u32) -> (u32, u32, u32, u32) {
    let (eax, ebx, ecx, edx): (u32, u32, u32, u32);
    unsafe {
        core::arch::asm!(
            "push rbx",
            "cpuid",
            "mov {ebx_out:e}, ebx",
            "pop rbx",
            inout("eax") leaf => eax,
            inout("ecx") subleaf => ecx,
            ebx_out = out(reg) ebx,
            lateout("edx") edx,
            options(nomem, preserves_flags)
        );
    }
    (eax, ebx, ecx, edx)
}

#[inline]
fn hw_entropy_u64() -> u64 {
    unsafe {
        let (_, _, ecx1, _) = cpuid(1, 0);
        let has_rdrand = (ecx1 & (1 << 30)) != 0;
        let (max_leaf, _, _, _) = cpuid(0, 0);
        let has_rdseed = if max_leaf >= 7 {
            let (_, ebx7, _, _) = cpuid(7, 0);
            (ebx7 & (1 << 18)) != 0
        } else {
            false
        };

        if has_rdseed {
            for _ in 0..16 {
                let val: u64;
                let ok: u8;
                core::arch::asm!(
                    "rdseed {val}",
                    "setc {ok}",
                    val = out(reg) val,
                    ok = out(reg_byte) ok,
                    options(nomem, nostack)
                );
                if ok != 0 {
                    return val;
                }
            }
        }
        if has_rdrand {
            for _ in 0..16 {
                let val: u64;
                let ok: u8;
                core::arch::asm!(
                    "rdrand {val}",
                    "setc {ok}",
                    val = out(reg) val,
                    ok = out(reg_byte) ok,
                    options(nomem, nostack)
                );
                if ok != 0 {
                    return val;
                }
            }
        }
        let lo: u32;
        let hi: u32;
        core::arch::asm!("rdtsc", out("eax") lo, out("edx") hi, options(nomem, nostack));
        let tsc = ((hi as u64) << 32) | (lo as u64);
        let ticks = crate::ffi::sched_get_total_ticks();
        tsc ^ ticks.rotate_left(29) ^ 0x9E37_79B9_7F4A_7C15
    }
}

#[inline]
fn qr(s: &mut [u32; 16], a: usize, b: usize, c: usize, d: usize) {
    s[a] = s[a].wrapping_add(s[b]); s[d] = (s[d] ^ s[a]).rotate_left(16);
    s[c] = s[c].wrapping_add(s[d]); s[b] = (s[b] ^ s[c]).rotate_left(12);
    s[a] = s[a].wrapping_add(s[b]); s[d] = (s[d] ^ s[a]).rotate_left(8);
    s[c] = s[c].wrapping_add(s[d]); s[b] = (s[b] ^ s[c]).rotate_left(7);
}

fn chacha20_block(key: &[u32; 8], counter: u64) -> [u8; 64] {
    let mut state = [
        0x6170_7865u32, 0x3320_646eu32, 0x7962_2d32u32, 0x6b20_6574u32,
        key[0], key[1], key[2], key[3],
        key[4], key[5], key[6], key[7],
        (counter & 0xFFFF_FFFF) as u32,
        (counter >> 32) as u32,
        0x2465_7861u32,
        0x9182_7364u32,
    ];
    let init = state;
    for _ in 0..10 {
        qr(&mut state, 0, 4, 8, 12);
        qr(&mut state, 1, 5, 9, 13);
        qr(&mut state, 2, 6, 10, 14);
        qr(&mut state, 3, 7, 11, 15);
        qr(&mut state, 0, 5, 10, 15);
        qr(&mut state, 1, 6, 11, 12);
        qr(&mut state, 2, 7, 8, 13);
        qr(&mut state, 3, 4, 9, 14);
    }
    let mut out = [0u8; 64];
    for i in 0..16 {
        let v = state[i].wrapping_add(init[i]);
        out[i * 4..i * 4 + 4].copy_from_slice(&v.to_le_bytes());
    }
    out
}

pub(in crate::posix) fn fill_random_bytes(out: &mut [u8]) {
    let mut rng = CSPRNG.lock();
    if !rng.inited {
        for i in 0..4 {
            let e = hw_entropy_u64();
            rng.key[i * 2] = e as u32;
            rng.key[i * 2 + 1] = (e >> 32) as u32;
        }
        rng.counter = hw_entropy_u64();
        rng.inited = true;
    } else {

        let e = hw_entropy_u64();
        rng.key[0] ^= e as u32;
        rng.key[1] ^= (e >> 32) as u32;
    }
    let mut pos = 0usize;
    while pos < out.len() {
        let blk = chacha20_block(&rng.key, rng.counter);
        rng.counter = rng.counter.wrapping_add(1);
        let take = (out.len() - pos).min(64);
        out[pos..pos + take].copy_from_slice(&blk[..take]);
        pos += take;
    }
}

pub(in crate::posix) fn next_random_u64() -> u64 {
    let mut buf = [0u8; 8];
    fill_random_bytes(&mut buf);
    u64::from_le_bytes(buf)
}

#[allow(dead_code)]
pub(in crate::posix) fn zeroed_copy<T: Copy>() -> T {
    unsafe { zeroed() }
}
