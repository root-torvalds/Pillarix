use crate::ffi::{free, sched_current_tgid, vm_map_user};
use crate::posix::{current_is_root, current_uid};
use crate::sync::IrqSpinlock;

use super::uaccess::alloc_page_aligned_zeroed;

const SHM_SLOTS: usize = 64;
const SHM_MAX_SIZE: usize = 16 * 1024 * 1024;
const SHM_MAX_ATTACHED: usize = 16;

#[derive(Copy, Clone)]
pub(crate) struct ShmHandle {
    pub id: i32,
    pub generation: u64,
    pub ptr: usize,
    pub size: usize,
}

impl ShmHandle {
    pub(crate) const fn empty() -> Self {
        Self {
            id: -1,
            generation: 0,
            ptr: 0,
            size: 0,
        }
    }

    pub(crate) const fn is_valid(&self) -> bool {
        self.id >= 0 && self.generation != 0
    }
}

#[derive(Copy, Clone)]
struct ShmSlot {
    used: bool,
    owner_alive: bool,
    generation: u64,
    refcount: u32,
    raw_ptr: usize,
    aligned_ptr: usize,
    size: usize,
    owner_uid: u32,
    owner_tgid: i32,
    world_shared: bool,
    // Уникальные tgid сторонних процессов, отобразивших регион через shm_map.
    // Каждый элемент != -1 удерживает 1 единицу refcount до выхода процесса.
    attached_tgids: [i32; SHM_MAX_ATTACHED],
}

impl ShmSlot {
    const fn empty() -> Self {
        Self {
            used: false,
            owner_alive: false,
            generation: 0,
            refcount: 0,
            raw_ptr: 0,
            aligned_ptr: 0,
            size: 0,
            owner_uid: 0,
            owner_tgid: -1,
            world_shared: false,
            attached_tgids: [-1; SHM_MAX_ATTACHED],
        }
    }
}

struct ShmPool {
    next_gen: u64,
    slots: [ShmSlot; SHM_SLOTS],
}

static SHM_LOCK: IrqSpinlock<ShmPool> = IrqSpinlock::new(ShmPool {
    next_gen: 1,
    slots: [ShmSlot::empty(); SHM_SLOTS],
});

fn slot_has_attached_tgid(slot: &ShmSlot, tgid: i32) -> bool {
    if tgid < 0 {
        return false;
    }
    for &m in &slot.attached_tgids {
        if m == tgid {
            return true;
        }
    }
    false
}

fn slot_attach_tgid(slot: &mut ShmSlot, tgid: i32) -> bool {
    if tgid < 0 {
        return false;
    }
    for m in &mut slot.attached_tgids {
        if *m == -1 {
            *m = tgid;
            return true;
        }
    }
    false
}

pub(crate) fn shm_acquire_owned(id: i32, tgid: i32) -> Option<ShmHandle> {
    if id < 0 || (id as usize) >= SHM_SLOTS {
        return None;
    }
    let is_root = current_is_root();
    let mut shm = SHM_LOCK.lock();
    let slot = &mut shm.slots[id as usize];
    if !slot.used || !slot.owner_alive {
        return None;
    }
    if slot.owner_tgid != tgid && !is_root {
        return None;
    }
    let Some(new_rc) = slot.refcount.checked_add(1) else {
        return None;
    };
    slot.refcount = new_rc;
    Some(ShmHandle {
        id,
        generation: slot.generation,
        ptr: slot.aligned_ptr,
        size: slot.size,
    })
}

pub(crate) fn shm_release(handle: ShmHandle) {
    if !handle.is_valid() || (handle.id as usize) >= SHM_SLOTS {
        return;
    }
    let to_free = {
        let mut shm = SHM_LOCK.lock();
        let slot = &mut shm.slots[handle.id as usize];
        if slot.used && slot.generation == handle.generation {
            slot.refcount = slot.refcount.saturating_sub(1);
            if slot.refcount == 0 {
                let raw = slot.raw_ptr;
                *slot = ShmSlot::empty();
                raw
            } else {
                0
            }
        } else {
            0
        }
    };
    if to_free != 0 {
        unsafe { free(to_free as *mut u8) };
    }
}

pub(crate) fn shm_cleanup_tgid(tgid: i32) {
    if tgid < 0 {
        return;
    }
    let mut to_free = [0usize; SHM_SLOTS];
    let mut count = 0usize;
    {
        let mut shm = SHM_LOCK.lock();
        for slot in shm.slots.iter_mut() {
            if !slot.used {
                continue;
            }
            if slot.owner_tgid == tgid && slot.owner_alive {
                slot.owner_alive = false;
                slot.refcount = slot.refcount.saturating_sub(1);
            }
            for m in slot.attached_tgids.iter_mut() {
                if *m == tgid {
                    *m = -1;
                    slot.refcount = slot.refcount.saturating_sub(1);
                }
            }
            if slot.refcount == 0 {
                to_free[count] = slot.raw_ptr;
                count += 1;
                *slot = ShmSlot::empty();
            }
        }
    }
    for &raw in &to_free[..count] {
        if raw != 0 {
            unsafe { free(raw as *mut u8) };
        }
    }
}

pub(crate) fn shm_alloc(size: u64, flags: u64) -> i64 {
    if size == 0 || size > SHM_MAX_SIZE as u64 {
        return -1;
    }
    let Some((raw, aligned, sz)) = alloc_page_aligned_zeroed(size as usize) else {
        return -1;
    };

    // Выполняем vm_map_user вне SHM_LOCK, чтобы не нарушать порядок блокировок (vm_lock не под shm_lock).
    if unsafe { vm_map_user(aligned as *mut u8, sz as u64, 0) } != 0 {
        unsafe { free(raw) };
        return -1;
    }

    let uid = current_uid();
    let tgid = unsafe { sched_current_tgid() };

    let slot_idx = {
        let mut shm = SHM_LOCK.lock();
        let mut found = None;
        for i in 0..SHM_SLOTS {
            if !shm.slots[i].used {
                let mut generation = shm.next_gen;
                if generation == 0 {
                    generation = 1;
                }
                shm.next_gen = generation.wrapping_add(1);
                shm.slots[i] = ShmSlot {
                    used: true,
                    owner_alive: true,
                    generation,
                    refcount: 1,
                    raw_ptr: raw as usize,
                    aligned_ptr: aligned,
                    size: sz,
                    owner_uid: uid,
                    owner_tgid: tgid,
                    world_shared: (flags & 1) != 0,
                    attached_tgids: [-1; SHM_MAX_ATTACHED],
                };
                found = Some(i);
                break;
            }
        }
        found
    };

    if let Some(i) = slot_idx {
        i as i64
    } else {
        unsafe { free(raw) };
        -1
    }
}

pub(crate) fn shm_map(id: u64) -> i64 {
    if id >= SHM_SLOTS as u64 {
        return 0;
    }
    let uid = current_uid();
    let tgid = unsafe { sched_current_tgid() };
    let is_root = current_is_root();
    let idx = id as usize;

    let (generation, ptr, size) = {
        let mut shm = SHM_LOCK.lock();
        let slot = &mut shm.slots[idx];
        if !slot.used || slot.refcount == 0 {
            return 0;
        }
        if !is_root && !slot.world_shared && slot.owner_uid != uid && slot.owner_tgid != tgid {
            return 0;
        }
        // Не позволяем новым посторонним процессам отображать регион после выхода владельца.
        if !slot.owner_alive && !slot_has_attached_tgid(slot, tgid) {
            return 0;
        }
        let Some(new_rc) = slot.refcount.checked_add(1) else {
            return 0;
        };
        // Временный pin удерживает backing-память на время vm_map_user вне SHM_LOCK.
        slot.refcount = new_rc;
        (slot.generation, slot.aligned_ptr as *mut u8, slot.size)
    };

    let rc = unsafe { vm_map_user(ptr, size as u64, 0) };

    let to_free = {
        let mut shm = SHM_LOCK.lock();
        let slot = &mut shm.slots[idx];
        if slot.used && slot.generation == generation {
            if rc == 0
                && tgid >= 0
                && tgid != slot.owner_tgid
                && !slot_has_attached_tgid(slot, tgid)
                && slot_attach_tgid(slot, tgid)
            {
                // Временный pin конвертируется в ссылку процесса-маппера до shm_cleanup_tgid(tgid).
                0
            } else {
                slot.refcount = slot.refcount.saturating_sub(1);
                if slot.refcount == 0 {
                    let raw = slot.raw_ptr;
                    *slot = ShmSlot::empty();
                    raw
                } else {
                    0
                }
            }
        } else {
            0
        }
    };

    if to_free != 0 {
        unsafe { free(to_free as *mut u8) };
    }

    if rc != 0 {
        return 0;
    }
    ptr as u64 as i64
}
