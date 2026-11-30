use crate::ffi::{free, vm_map_user};
use crate::sync::IrqSpinlock;

use super::uaccess::alloc_page_aligned_zeroed;

const SHM_SLOTS: usize = 64;
const SHM_MAX_SIZE: usize = 16 * 1024 * 1024;

#[derive(Copy, Clone)]
#[allow(dead_code)]
struct ShmSlot {
    used: bool,
    raw_ptr: usize,
    aligned_ptr: usize,
    size: usize,
}

struct ShmPool {
    slots: [ShmSlot; SHM_SLOTS],
}

static SHM_LOCK: IrqSpinlock<ShmPool> = IrqSpinlock::new(ShmPool {
    slots: [ShmSlot {
        used: false,
        raw_ptr: 0,
        aligned_ptr: 0,
        size: 0,
    }; SHM_SLOTS],
});

pub(crate) fn shm_get_region(id: i32) -> Option<(usize, usize)> {
    if id < 0 || (id as usize) >= SHM_SLOTS {
        return None;
    }
    let shm = SHM_LOCK.lock();
    let s = shm.slots[id as usize];
    if s.used {
        Some((s.aligned_ptr, s.size))
    } else {
        None
    }
}

pub(crate) fn shm_alloc(size: u64) -> i64 {
    if size == 0 || size > SHM_MAX_SIZE as u64 {
        return -1;
    }
    let Some((raw, aligned, sz)) = alloc_page_aligned_zeroed(size as usize) else {
        return -1;
    };

    let mut shm = SHM_LOCK.lock();
    for i in 0..SHM_SLOTS {
        if !shm.slots[i].used {
            if unsafe { vm_map_user(aligned as *mut u8, sz as u64, 0) } != 0 {
                unsafe { free(raw) };
                return -1;
            }
            shm.slots[i] = ShmSlot {
                used: true,
                raw_ptr: raw as usize,
                aligned_ptr: aligned,
                size: sz,
            };
            return i as i64;
        }
    }

    unsafe { free(raw) };
    -1
}

pub(crate) fn shm_map(id: u64) -> i64 {
    if id >= SHM_SLOTS as u64 {
        return 0;
    }
    let shm = SHM_LOCK.lock();
    let slot = shm.slots[id as usize];
    if !slot.used {
        return 0;
    }
    let ptr = slot.aligned_ptr as *mut u8;
    if unsafe { vm_map_user(ptr, slot.size as u64, 0) } != 0 {
        return 0;
    }
    ptr as u64 as i64
}
