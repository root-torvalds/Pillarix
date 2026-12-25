use crate::ffi::{
    sched_block_current, sched_current_tgid, sched_current_tid, sched_prepare_block_current,
    sched_wake_task, sched_yield,
};
use crate::posix::current_is_root;
use crate::sync::IrqSpinlock;
use crate::syscall::{shm_acquire_handle, shm_acquire_owned, shm_release, ShmHandle};

pub const MAX_SERVICES: usize = 16;
pub const SVC_NAME_LEN: usize = 32;
pub const SVC_Q_CAP: usize = 16;
pub const SVC_SLOT_STRIDE: usize = 262144; // 256K per slot (4M total)
const SVC_WAITQ_CAP: usize = 32;

#[derive(Copy, Clone, Eq, PartialEq)]
#[repr(u8)]
pub enum ReqState {
    Free = 0,
    Pending = 1,
    InProgress = 2,
    Done = 3,
    Dead = 4,
    Reserved = 5,
    Reading = 6,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub struct SvcMsg {
    pub op: u32,
    pub flags: u32,
    pub arg0: u64,
    pub arg1: u64,
    pub arg2: u64,
    pub arg3: u64,
    pub data_ptr: u64,
    pub data_len: u32,
    pub out_cap: u32,
    pub out_ptr: u64,
    pub out_len: u32,
    pub reserved: u32,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub struct SvcReq {
    pub req_id: u32,
    pub op: u32,
    pub arg0: u64,
    pub arg1: u64,
    pub arg2: u64,
    pub arg3: u64,
    pub shm_off: u32,
    pub data_len: u32,
    pub out_cap: u32,
    pub caller_tid: i32,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub struct SvcReply {
    pub ret_val: i64,
    pub out_len: u32,
    pub reserved: u32,
}

const _: () = {
    assert!(core::mem::size_of::<SvcMsg>() == 72);
    assert!(core::mem::offset_of!(SvcMsg, arg0) == 8);
    assert!(core::mem::offset_of!(SvcMsg, data_ptr) == 40);
    assert!(core::mem::offset_of!(SvcMsg, data_len) == 48);
    assert!(core::mem::offset_of!(SvcMsg, out_cap) == 52);
    assert!(core::mem::offset_of!(SvcMsg, out_ptr) == 56);
    assert!(core::mem::offset_of!(SvcMsg, out_len) == 64);
    assert!(core::mem::offset_of!(SvcMsg, reserved) == 68);

    assert!(core::mem::size_of::<SvcReq>() == 56);
    assert!(core::mem::offset_of!(SvcReq, arg0) == 8);
    assert!(core::mem::offset_of!(SvcReq, shm_off) == 40);
    assert!(core::mem::offset_of!(SvcReq, data_len) == 44);
    assert!(core::mem::offset_of!(SvcReq, out_cap) == 48);
    assert!(core::mem::offset_of!(SvcReq, caller_tid) == 52);

    assert!(core::mem::size_of::<SvcReply>() == 16);
    assert!(core::mem::offset_of!(SvcReply, out_len) == 8);
    assert!(core::mem::offset_of!(SvcReply, reserved) == 12);
};

#[derive(Copy, Clone)]
struct SvcWaitQueue {
    tids: [i32; SVC_WAITQ_CAP],
    len: u8,
}

impl SvcWaitQueue {
    const fn new() -> Self {
        Self {
            tids: [0; SVC_WAITQ_CAP],
            len: 0,
        }
    }

    fn add(&mut self, tid: i32) {
        if tid < 0 {
            return;
        }
        let n = self.len as usize;
        for i in 0..n {
            if self.tids[i] == tid {
                return;
            }
        }
        if n < SVC_WAITQ_CAP {
            self.tids[n] = tid;
            self.len = (n + 1) as u8;
        }
    }

    fn remove(&mut self, tid: i32) {
        let n = self.len as usize;
        for i in 0..n {
            if self.tids[i] == tid {
                self.tids[i] = self.tids[n - 1];
                self.len = (n - 1) as u8;
                return;
            }
        }
    }

    fn drain(&mut self, out: &mut [i32; SVC_WAITQ_CAP]) -> usize {
        let n = self.len as usize;
        for i in 0..n {
            out[i] = self.tids[i];
        }
        self.len = 0;
        n
    }
}

#[derive(Copy, Clone)]
struct ReqSlot {
    state: ReqState,
    generation: u64,
    caller_tid: i32,
    op: u32,
    arg0: u64,
    arg1: u64,
    arg2: u64,
    arg3: u64,
    data_len: u32,
    out_cap: u32,
    ret_val: i64,
    out_len: u32,
}

impl ReqSlot {
    const fn empty() -> Self {
        Self {
            state: ReqState::Free,
            generation: 0,
            caller_tid: -1,
            op: 0,
            arg0: 0,
            arg1: 0,
            arg2: 0,
            arg3: 0,
            data_len: 0,
            out_cap: 0,
            ret_val: 0,
            out_len: 0,
        }
    }
}

#[derive(Copy, Clone)]
struct ServiceEntry {
    used: bool,
    name: [u8; SVC_NAME_LEN],
    name_len: usize,
    owner_tid: i32,
    shm: ShmHandle,
    reqs: [ReqSlot; SVC_Q_CAP],
    free_waiters: SvcWaitQueue,
}

impl ServiceEntry {
    const fn empty() -> Self {
        Self {
            used: false,
            name: [0; SVC_NAME_LEN],
            name_len: 0,
            owner_tid: -1,
            shm: ShmHandle::empty(),
            reqs: [ReqSlot::empty(); SVC_Q_CAP],
            free_waiters: SvcWaitQueue::new(),
        }
    }

    fn has_active_reqs(&self) -> bool {
        for r in self.reqs.iter() {
            if r.state != ReqState::Free {
                return true;
            }
        }
        false
    }
}

struct SvcTable {
    next_gen: u64,
    entries: [ServiceEntry; MAX_SERVICES],
}

static SVC_LOCK: IrqSpinlock<SvcTable> = IrqSpinlock::new(SvcTable {
    next_gen: 1,
    entries: [ServiceEntry::empty(); MAX_SERVICES],
});

fn find_svc_idx(tbl: &SvcTable, name: &[u8]) -> Option<usize> {
    for i in 0..MAX_SERVICES {
        if tbl.entries[i].used && tbl.entries[i].name_len == name.len() {
            if &tbl.entries[i].name[..name.len()] == name {
                return Some(i);
            }
        }
    }
    None
}

pub fn svc_exists(name: &str) -> bool {
    let tbl = SVC_LOCK.lock();
    find_svc_idx(&tbl, name.as_bytes()).is_some()
}

pub fn svc_owner_tid(name: &str) -> Option<i32> {
    let tbl = SVC_LOCK.lock();
    find_svc_idx(&tbl, name.as_bytes()).map(|i| tbl.entries[i].owner_tid)
}

fn is_privileged_svc_name(name: &str) -> bool {
    name.starts_with("blk.")
        || name.starts_with("gpu.")
        || name.starts_with("sys.")
        || name.starts_with("auth.")
        || name.starts_with("drv.")
        || name.starts_with("vfs.")
}

pub fn svc_register(name: &str, shm_id: i32) -> i64 {
    let nb = name.as_bytes();
    if nb.is_empty() || nb.len() >= SVC_NAME_LEN {
        return -22;
    }
    if is_privileged_svc_name(name) && !current_is_root() {
        return -1; // root only for system names
    }
    let tgid = unsafe { sched_current_tgid() };
    let Some(shm) = shm_acquire_owned(shm_id, tgid) else {
        return -22;
    };
    if shm.size < SVC_Q_CAP * SVC_SLOT_STRIDE {
        shm_release(shm);
        return -12;
    }
    let tid = unsafe { sched_current_tid() };
    let is_root = current_is_root();
    let mut release_shm = ShmHandle::empty();
    let mut wake_list = [-1i32; SVC_Q_CAP];
    let mut wake_cnt = 0usize;
    let mut free_wake = [0i32; SVC_WAITQ_CAP];
    let mut free_wake_cnt = 0usize;
    let ret = {
        let mut tbl = SVC_LOCK.lock();
        let idx_res = if let Some(existing) = find_svc_idx(&tbl, nb) {
            if tbl.entries[existing].owner_tid != tid && !is_root {
                release_shm = shm;
                Err(-17)
            } else if tbl.entries[existing].has_active_reqs() {
                // wait for active clients to leave
                release_shm = shm;
                Err(-16)
            } else {
                Ok(existing)
            }
        } else {
            let mut free_idx = None;
            for i in 0..MAX_SERVICES {
                if !tbl.entries[i].used && !tbl.entries[i].has_active_reqs() {
                    free_idx = Some(i);
                    break;
                }
            }
            match free_idx {
                Some(i) => Ok(i),
                None => {
                    release_shm = shm;
                    Err(-28)
                }
            }
        };

        match idx_res {
            Err(e) => e,
            Ok(idx) => {
                for r in tbl.entries[idx].reqs.iter_mut() {
                    if r.state == ReqState::Reserved
                        || r.state == ReqState::Pending
                        || r.state == ReqState::InProgress
                    {
                        r.ret_val = -5;
                        r.out_len = 0;
                        r.state = ReqState::Dead;
                        if r.caller_tid >= 0 && wake_cnt < wake_list.len() {
                            wake_list[wake_cnt] = r.caller_tid;
                            wake_cnt += 1;
                        }
                    }
                }
                free_wake_cnt = tbl.entries[idx].free_waiters.drain(&mut free_wake);
                release_shm = tbl.entries[idx].shm;
                tbl.entries[idx] = ServiceEntry::empty();
                tbl.entries[idx].used = true;
                tbl.entries[idx].name[..nb.len()].copy_from_slice(nb);
                tbl.entries[idx].name_len = nb.len();
                tbl.entries[idx].owner_tid = tid;
                tbl.entries[idx].shm = shm;
                idx as i64
            }
        }
    };
    for &ctid in &wake_list[..wake_cnt] {
        if ctid >= 0 {
            unsafe { sched_wake_task(ctid) };
        }
    }
    for &wtid in &free_wake[..free_wake_cnt] {
        unsafe { sched_wake_task(wtid) };
    }
    if release_shm.is_valid() {
        shm_release(release_shm);
    }
    ret
}

pub fn svc_recv(svc_id: usize, out_req: &mut SvcReq) -> i64 {
    if svc_id >= MAX_SERVICES {
        return -22;
    }
    loop {
        {
            let mut tbl = SVC_LOCK.lock();
            if !tbl.entries[svc_id].used {
                return -2;
            }
            let cur_tid = unsafe { sched_current_tid() };
            if tbl.entries[svc_id].owner_tid != cur_tid && !current_is_root() {
                return -1;
            }
            for r in 0..SVC_Q_CAP {
                if tbl.entries[svc_id].reqs[r].state == ReqState::Pending {
                    tbl.entries[svc_id].reqs[r].state = ReqState::InProgress;
                    let slot = tbl.entries[svc_id].reqs[r];
                    *out_req = SvcReq {
                        req_id: r as u32,
                        op: slot.op,
                        arg0: slot.arg0,
                        arg1: slot.arg1,
                        arg2: slot.arg2,
                        arg3: slot.arg3,
                        shm_off: (r * SVC_SLOT_STRIDE) as u32,
                        data_len: slot.data_len,
                        out_cap: slot.out_cap,
                        caller_tid: slot.caller_tid,
                    };
                    return 0;
                }
            }
            unsafe { sched_prepare_block_current() };
        }
        unsafe { sched_block_current() };
    }
}

pub fn svc_reply(svc_id: usize, req_id: usize, ret_val: i64, out_len: u32) -> i64 {
    if svc_id >= MAX_SERVICES || req_id >= SVC_Q_CAP {
        return -22;
    }
    let caller_tid = {
        let mut tbl = SVC_LOCK.lock();
        if !tbl.entries[svc_id].used {
            return -2;
        }
        let cur_tid = unsafe { sched_current_tid() };
        if tbl.entries[svc_id].owner_tid != cur_tid && !current_is_root() {
            return -1;
        }
        let slot = &mut tbl.entries[svc_id].reqs[req_id];
        if slot.state != ReqState::InProgress {
            return -22;
        }
        slot.ret_val = ret_val;
        slot.out_len = out_len.min(slot.out_cap);
        slot.state = ReqState::Done;
        slot.caller_tid
    };
    if caller_tid >= 0 {
        unsafe { sched_wake_task(caller_tid) };
    }
    0
}

pub fn svc_call_kernel(
    name: &str,
    op: u32,
    args: [u64; 4],
    in_data: &[u8],
    out_data: &mut [u8],
) -> Result<(i64, usize), i64> {
    if in_data.len() > SVC_SLOT_STRIDE || out_data.len() > SVC_SLOT_STRIDE {
        return Err(-22);
    }
    let caller_tid = unsafe { sched_current_tid() };
    let (svc_id, req_id, req_gen, pinned_shm);

    // reserve slot (Free -> Reserved)
    loop {
        {
            let mut tbl = SVC_LOCK.lock();
            let Some(sid) = find_svc_idx(&tbl, name.as_bytes()) else {
                return Err(-2);
            };
            if tbl.entries[sid].owner_tid == caller_tid && caller_tid >= 0 {
                return Err(-35);
            }
            let mut free_r = None;
            for r in 0..SVC_Q_CAP {
                if tbl.entries[sid].reqs[r].state == ReqState::Free {
                    free_r = Some(r);
                    break;
                }
            }
            if let Some(r) = free_r {
                // Удерживаем ссылку на SHM сервиса на всё время svc_call_kernel,
                // чтобы падение сервиса не освободило буфер до выхода клиента.
                let Some(shm_pin) = shm_acquire_handle(tbl.entries[sid].shm) else {
                    return Err(-5);
                };
                let mut req_generation = tbl.next_gen;
                if req_generation == 0 {
                    req_generation = 1;
                }
                tbl.next_gen = req_generation.wrapping_add(1);
                tbl.entries[sid].free_waiters.remove(caller_tid);
                tbl.entries[sid].reqs[r] = ReqSlot {
                    state: ReqState::Reserved,
                    generation: req_generation,
                    caller_tid,
                    op,
                    arg0: args[0],
                    arg1: args[1],
                    arg2: args[2],
                    arg3: args[3],
                    data_len: in_data.len() as u32,
                    out_cap: out_data.len() as u32,
                    ret_val: 0,
                    out_len: 0,
                };
                svc_id = sid;
                req_id = r;
                req_gen = req_generation;
                pinned_shm = shm_pin;
                break;
            }
            if caller_tid >= 0 {
                tbl.entries[sid].free_waiters.add(caller_tid);
                unsafe { sched_prepare_block_current() };
            }
        }
        if caller_tid >= 0 {
            unsafe { sched_block_current() };
        } else {
            unsafe { sched_yield() };
        }
    }

    // copy request outside SVC_LOCK
    let shm_ptr = pinned_shm.ptr;
    if !in_data.is_empty() {
        let slot_addr = shm_ptr + req_id * SVC_SLOT_STRIDE;
        unsafe {
            core::ptr::copy_nonoverlapping(
                in_data.as_ptr(),
                slot_addr as *mut u8,
                in_data.len(),
            );
        }
    }

    // publish (Reserved -> Pending)
    let mut wake_free_buf = [0i32; SVC_WAITQ_CAP];
    let mut wake_free_cnt = 0usize;
    let commit_res = {
        let mut tbl = SVC_LOCK.lock();
        let slot = tbl.entries[svc_id].reqs[req_id];
        if slot.generation != req_gen {
            Err(-5)
        } else if slot.state == ReqState::Dead || !tbl.entries[svc_id].used {
            let err = if slot.ret_val != 0 { slot.ret_val } else { -5 };
            tbl.entries[svc_id].reqs[req_id] = ReqSlot::empty();
            wake_free_cnt = tbl.entries[svc_id].free_waiters.drain(&mut wake_free_buf);
            if !tbl.entries[svc_id].used && !tbl.entries[svc_id].has_active_reqs() {
                tbl.entries[svc_id] = ServiceEntry::empty();
            }
            Err(err)
        } else {
            tbl.entries[svc_id].reqs[req_id].state = ReqState::Pending;
            Ok(tbl.entries[svc_id].owner_tid)
        }
    };
    let owner_tid = match commit_res {
        Ok(otid) => otid,
        Err(e) => {
            for &wtid in &wake_free_buf[..wake_free_cnt] {
                unsafe { sched_wake_task(wtid) };
            }
            shm_release(pinned_shm);
            return Err(e);
        }
    };

    if owner_tid >= 0 {
        unsafe { sched_wake_task(owner_tid) };
    }

    // wait and copy reply outside SVC_LOCK
    wake_free_cnt = 0;
    let res = loop {
        let step = {
            let mut tbl = SVC_LOCK.lock();
            let slot = tbl.entries[svc_id].reqs[req_id];
            if slot.generation != req_gen {
                break Err(-5);
            }
            if slot.state == ReqState::Done {
                let ret = slot.ret_val;
                let olen = (slot.out_len as usize).min(out_data.len());
                if olen > 0 {
                    tbl.entries[svc_id].reqs[req_id].state = ReqState::Reading;
                    Some((ret, olen))
                } else {
                    tbl.entries[svc_id].reqs[req_id] = ReqSlot::empty();
                    wake_free_cnt = tbl.entries[svc_id].free_waiters.drain(&mut wake_free_buf);
                    if !tbl.entries[svc_id].used && !tbl.entries[svc_id].has_active_reqs() {
                        tbl.entries[svc_id] = ServiceEntry::empty();
                    }
                    break Ok((ret, 0));
                }
            } else if slot.state == ReqState::Dead {
                let ret = if slot.ret_val != 0 { slot.ret_val } else { -5 };
                tbl.entries[svc_id].reqs[req_id] = ReqSlot::empty();
                wake_free_cnt = tbl.entries[svc_id].free_waiters.drain(&mut wake_free_buf);
                if !tbl.entries[svc_id].used && !tbl.entries[svc_id].has_active_reqs() {
                    tbl.entries[svc_id] = ServiceEntry::empty();
                }
                break Err(ret);
            } else {
                if caller_tid >= 0 {
                    unsafe { sched_prepare_block_current() };
                }
                None
            }
        };
        if let Some((ret, olen)) = step {
            let slot_addr = shm_ptr + req_id * SVC_SLOT_STRIDE;
            unsafe {
                core::ptr::copy_nonoverlapping(
                    slot_addr as *const u8,
                    out_data.as_mut_ptr(),
                    olen,
                );
            }
            {
                let mut tbl = SVC_LOCK.lock();
                if tbl.entries[svc_id].reqs[req_id].generation == req_gen {
                    tbl.entries[svc_id].reqs[req_id] = ReqSlot::empty();
                    wake_free_cnt = tbl.entries[svc_id].free_waiters.drain(&mut wake_free_buf);
                    if !tbl.entries[svc_id].used && !tbl.entries[svc_id].has_active_reqs() {
                        tbl.entries[svc_id] = ServiceEntry::empty();
                    }
                }
            }
            break Ok((ret, olen));
        }
        if caller_tid >= 0 {
            unsafe { sched_block_current() };
        } else {
            unsafe {
                sched_yield();
                core::arch::asm!("sti; hlt", options(nomem, nostack));
            }
        }
    };

    for &wtid in &wake_free_buf[..wake_free_cnt] {
        unsafe { sched_wake_task(wtid) };
    }
    shm_release(pinned_shm);
    res
}

pub fn svc_cleanup_tid(tid: i32) {
    for idx in 0..MAX_SERVICES {
        let mut wake_list = [-1i32; SVC_Q_CAP];
        let mut wake_cnt = 0usize;
        let mut free_wake = [0i32; SVC_WAITQ_CAP];
        let mut free_wake_cnt = 0usize;
        let mut release_shm = ShmHandle::empty();
        {
            let mut tbl = SVC_LOCK.lock();
            let entry = &mut tbl.entries[idx];
            if entry.used && entry.owner_tid == tid {
                let mut has_active = false;
                for r in entry.reqs.iter_mut() {
                    if r.state == ReqState::Reserved
                        || r.state == ReqState::Pending
                        || r.state == ReqState::InProgress
                    {
                        r.ret_val = -5;
                        r.out_len = 0;
                        r.state = ReqState::Dead;
                        has_active = true;
                        if r.caller_tid >= 0 && wake_cnt < wake_list.len() {
                            wake_list[wake_cnt] = r.caller_tid;
                            wake_cnt += 1;
                        }
                    } else if r.state != ReqState::Free {
                        has_active = true;
                    }
                }
                free_wake_cnt = entry.free_waiters.drain(&mut free_wake);
                if entry.shm.is_valid() {
                    release_shm = entry.shm;
                }
                entry.used = false;
                entry.owner_tid = -1;
                entry.name_len = 0;
                entry.shm = ShmHandle::empty();
                if !has_active {
                    *entry = ServiceEntry::empty();
                }
            }
        }
        for &ctid in &wake_list[..wake_cnt] {
            if ctid >= 0 {
                unsafe { sched_wake_task(ctid) };
            }
        }
        for &wtid in &free_wake[..free_wake_cnt] {
            unsafe { sched_wake_task(wtid) };
        }
        if release_shm.is_valid() {
            shm_release(release_shm);
        }
    }
}
