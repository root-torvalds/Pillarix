use core::mem::size_of;

use crate::ffi::{
    px_spawn, px_spawn_args, px_spawn_async, px_spawn_async_as, px_wait, sched_block_current_until,
    sched_get_cpu_task_count, sched_get_cpu_ticks, sched_get_total_ticks,
    sched_prepare_block_current, sched_set_task_prio, sched_snapshot_tasks_user, sched_yield, smp_cpu_count, sys_reset,
    sys_shutdown, user_ptr_ok_write,
};

use super::uaccess::{copy_user_cstr, write_to_user};

const MAX_TASKS: u64 = 128;
const TASK_INFO_SIZE: u64 = 96; // Размер структуры task_info_t в sched.h

#[repr(C, packed)]
#[derive(Copy, Clone)]
struct PxCpuInfo {
    cpu_id: u32,
    task_count: u32,
    ticks: u64,
}

pub(crate) fn spawn(path_ptr: u64, args_ptr: u64, async_mode: bool) -> i64 {
    let mut path_buf = [0u8; 300];
    if copy_user_cstr(path_ptr, &mut path_buf).is_none() {
        return -1;
    }
    if args_ptr != 0 {
        let mut args_buf = [0u8; 512];
        if copy_user_cstr(args_ptr, &mut args_buf).is_none() {
            return -1;
        }
        unsafe {
            if async_mode {
                px_spawn_async(path_buf.as_ptr(), args_buf.as_ptr()) as i64
            } else {
                px_spawn_args(path_buf.as_ptr(), args_buf.as_ptr()) as i64
            }
        }
    } else {
        unsafe {
            if async_mode {
                px_spawn_async(path_buf.as_ptr(), core::ptr::null()) as i64
            } else {
                px_spawn(path_buf.as_ptr()) as i64
            }
        }
    }
}

pub(crate) fn spawn_as(path_ptr: u64, args_ptr: u64, uid_gid: u64) -> i64 {
    if !crate::posix::current_is_root() {
        return -1;
    }
    let mut path_buf = [0u8; 300];
    if copy_user_cstr(path_ptr, &mut path_buf).is_none() {
        return -1;
    }
    let uid = (uid_gid >> 32) as u32;
    let gid = (uid_gid & 0xFFFF_FFFF) as u32;
    if args_ptr != 0 {
        let mut args_buf = [0u8; 512];
        if copy_user_cstr(args_ptr, &mut args_buf).is_none() {
            return -1;
        }
        unsafe { px_spawn_async_as(path_buf.as_ptr(), args_buf.as_ptr(), uid, gid) as i64 }
    } else {
        unsafe { px_spawn_async_as(path_buf.as_ptr(), core::ptr::null(), uid, gid) as i64 }
    }
}

pub(crate) fn wait(tid: u64) -> i64 {
    unsafe { px_wait(tid as i32) as i64 }
}

pub(crate) fn set_priority(tid: i64, prio: u64) -> i64 {
    unsafe { sched_set_task_prio(tid as i32, prio as i32) as i64 }
}

pub(crate) fn sleep_ms(ms: u64) -> i64 {
    let ticks = ms;
    if ticks == 0 {
        unsafe { sched_yield() };
    } else {
        let target = unsafe { sched_get_total_ticks() }.saturating_add(ticks);
        while unsafe { sched_get_total_ticks() } < target {
            unsafe {
                sched_prepare_block_current();
                sched_block_current_until(target);
            }
        }
    }
    0
}

pub(crate) fn ps(out_ptr: u64, max_items: u64) -> i64 {
    let count = max_items.min(MAX_TASKS);
    if count == 0 {
        return 0;
    }
    if count.checked_mul(TASK_INFO_SIZE).is_none() || out_ptr == 0 {
        return -14; // -EFAULT
    }
    unsafe { sched_snapshot_tasks_user(out_ptr, count as i32) as i64 }
}

pub(crate) fn cores(out_ptr: u64, max_items: u64) -> i64 {
    let cpu_cnt = unsafe { smp_cpu_count() }.max(0) as u64;
    let n = cpu_cnt.min(max_items);
    let Some(bytes) = n.checked_mul(size_of::<PxCpuInfo>() as u64) else {
        return -1;
    };
    if bytes > 0 && (out_ptr == 0 || unsafe { user_ptr_ok_write(out_ptr, bytes) == 0 }) {
        return -1;
    }
    for c in 0..(n as usize) {
        let info = PxCpuInfo {
            cpu_id: c as u32,
            task_count: unsafe { sched_get_cpu_task_count(c as i32) as u32 },
            ticks: unsafe { sched_get_cpu_ticks(c as i32) },
        };
        let dst = out_ptr + (c * size_of::<PxCpuInfo>()) as u64;
        let _ = write_to_user(dst, &info);
    }
    n as i64
}

pub(crate) fn reboot() -> i64 {
    if !crate::posix::current_is_root() { return -1; }
    unsafe { sys_reset() };
    0
}

pub(crate) fn shutdown() -> i64 {
    if !crate::posix::current_is_root() { return -1; }
    unsafe { sys_shutdown() };
    0
}
