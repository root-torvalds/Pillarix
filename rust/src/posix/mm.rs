use crate::ffi::{outb, sched_current_heap_bounds, user_ptr_ok, vm_map_user, vm_unmap_range};

fn mm_dbg_str(s: &str) {
    for b in s.bytes() {
        unsafe { outb(0x3F8, b) };
    }
}

fn mm_dbg_hex(mut v: u64) {
    mm_dbg_str("0x");
    for i in (0..16).rev() {
        let d = ((v >> (i * 4)) & 0xF) as u8;
        let c = if d < 10 { b'0' + d } else { b'a' + (d - 10) };
        unsafe { outb(0x3F8, c) };
    }
    let _ = &mut v;
}

fn mm_oom_log(reason: &str, len: u64, floor: u64, hend: u64, cand: u64) {
    mm_dbg_str("[mm] OOM ");
    mm_dbg_str(reason);
    mm_dbg_str(" len="); mm_dbg_hex(len);
    mm_dbg_str(" floor="); mm_dbg_hex(floor);
    mm_dbg_str(" hend="); mm_dbg_hex(hend);
    mm_dbg_str(" cand="); mm_dbg_hex(cand);
    mm_dbg_str("\n");
}
use crate::uaccess::is_user_range;
use super::constants::*;
use super::types::*;
use super::uaccess::SmapGuard;

pub(in crate::posix) fn vm_overlaps(a_start: u64, a_len: u64, b_start: u64, b_len: u64) -> bool {
    let a_end = a_start.saturating_add(a_len);
    let b_end = b_start.saturating_add(b_len);
    a_start < b_end && b_start < a_end
}

fn vm_insert_region(t: &mut TaskPosix, start: u64, len: u64) -> bool {
    for r in t.vm_regions.as_mut_slice().iter_mut() {
        if !r.used {
            *r = VmRegion { used: true, start, len };
            return true;
        }
    }
    t.vm_regions.push(VmRegion { used: true, start, len })
}

pub(in crate::posix) fn vm_alloc_region(t: &mut TaskPosix, hint: u64, len: u64, fixed: bool, exec: bool) -> Result<u64, i64> {
    let mut hstart = 0u64;
    let mut hend = 0u64;
    if unsafe { sched_current_heap_bounds(&mut hstart, &mut hend) } == 0 || hend <= hstart {
        hstart = t.brk_min;
        hend = t.brk_max;
    }
    let floor = t.brk_max.max(hstart);
    if hend <= floor || len > (hend - floor) {
        mm_oom_log("bounds", len, floor, hend, 0);
        return Err(-ENOMEM);
    }

    if fixed {
        if (hint & 4095) != 0 || hint < floor || hint.saturating_add(len) > hend {
            return Err(-EINVAL);
        }
        let end = hint + len;
        let n = t.vm_regions.len();
        for i in 0..n {
            let r = t.vm_regions.as_slice()[i];
            if !r.used || !vm_overlaps(r.start, r.len, hint, len) {
                continue;
            }
            let r_end = r.start + r.len;
            if r.start >= hint && r_end <= end {
                if let Some(slot) = t.vm_regions.get_mut(i) {
                    slot.used = false;
                }
            } else if r.start < hint && r_end > end {
                if let Some(slot) = t.vm_regions.get_mut(i) {
                    slot.len = hint - r.start;
                }
                let _ = vm_insert_region(t, end, r_end - end);
            } else if r.start < hint {
                if let Some(slot) = t.vm_regions.get_mut(i) {
                    slot.len = hint - r.start;
                }
            } else if let Some(slot) = t.vm_regions.get_mut(i) {
                slot.start = end;
                slot.len = r_end - end;
            }
        }
        if unsafe { vm_map_user(hint as *mut u8, len, if exec { 1 } else { 0 }) } != 0 {
            mm_oom_log("fixed-map", len, floor, hend, hint);
            return Err(-ENOMEM);
        }
        if !vm_insert_region(t, hint, len) {
            mm_oom_log("fixed-ins", len, floor, hend, hint);
            return Err(-ENOMEM);
        }
        { let _smap = SmapGuard::new(); unsafe { core::ptr::write_bytes(hint as *mut u8, 0, len as usize); } }
        return Ok(hint);
    }

    let mut cand = floor;
    loop {
        if cand.saturating_add(len) > hend {
            mm_oom_log("no-space", len, floor, hend, cand);
            return Err(-ENOMEM);
        }
        let mut conflict_end = 0u64;
        for &r in t.vm_regions.as_slice().iter() {
            if !r.used { continue; }
            if vm_overlaps(cand, len, r.start, r.len) {
                let re = r.start + r.len;
                if re > conflict_end { conflict_end = re; }
            }
        }
        if conflict_end == 0 {
            if unsafe { vm_map_user(cand as *mut u8, len, if exec { 1 } else { 0 }) } != 0 {
                mm_oom_log("map-fail", len, floor, hend, cand);
                return Err(-ENOMEM);
            }
            if !vm_insert_region(t, cand, len) {
                mm_oom_log("ins-fail", len, floor, hend, cand);
                return Err(-ENOMEM);
            }
            { let _smap = SmapGuard::new(); unsafe { core::ptr::write_bytes(cand as *mut u8, 0, len as usize); } }
            return Ok(cand);
        }
        cand = conflict_end.checked_next_multiple_of(4096).ok_or(-ENOMEM)?;
    }
}

pub(in crate::posix) fn vm_free_region(t: &mut TaskPosix, addr: u64, len: u64) -> i64 {
    if (addr & 4095) != 0 || len == 0 {
        return -EINVAL;
    }
    let Some(aligned_len) = len.checked_next_multiple_of(4096) else {
        return -EINVAL;
    };
    let end = addr.saturating_add(aligned_len);
    let n = t.vm_regions.len();
    for i in 0..n {
        let r = t.vm_regions.as_slice()[i];
        if !r.used || !vm_overlaps(r.start, r.len, addr, aligned_len) {
            continue;
        }
        let r_end = r.start + r.len;
        let ov_start = r.start.max(addr);
        let ov_end = r_end.min(end);
        if r.start >= addr && r_end <= end {
            if let Some(slot) = t.vm_regions.get_mut(i) {
                slot.used = false;
            }
        } else if r.start < addr && r_end > end {
            if let Some(slot) = t.vm_regions.get_mut(i) {
                slot.len = addr - r.start;
            }
            let _ = vm_insert_region(t, end, r_end - end);
        } else if r.start < addr {
            if let Some(slot) = t.vm_regions.get_mut(i) {
                slot.len = addr - r.start;
            }
        } else if let Some(slot) = t.vm_regions.get_mut(i) {
            slot.start = end;
            slot.len = r_end - end;
        }
        if ov_end > ov_start {
            let _ = unsafe { vm_unmap_range(ov_start, ov_end - ov_start) };
        }
    }
    0
}

pub(in crate::posix) fn vm_remap_region(
    t: &mut TaskPosix,
    old_addr: u64,
    old_len: u64,
    new_len: u64,
    flags: u64,
    new_addr_hint: u64,
) -> Result<u64, i64> {
    if (old_addr & 4095) != 0 || old_len == 0 || new_len == 0 {
        return Err(-EINVAL);
    }
    let Some(old_aligned) = old_len.checked_next_multiple_of(4096) else {
        return Err(-EINVAL);
    };
    let Some(new_aligned) = new_len.checked_next_multiple_of(4096) else {
        return Err(-EINVAL);
    };
    if !is_user_range(old_addr, old_aligned) || unsafe { user_ptr_ok(old_addr, old_aligned) } == 0 {
        return Err(-EFAULT);
    }
    let old_in_vma = t.vm_regions.as_slice().iter().any(|r| {
        r.used && old_addr >= r.start && old_addr.saturating_add(old_aligned) <= r.start.saturating_add(r.len)
    });
    if !old_in_vma {
        return Err(-EFAULT);
    }
    let Some(old_end) = old_addr.checked_add(old_aligned) else {
        return Err(-EFAULT);
    };
    let mut owned = false;
    for &r in t.vm_regions.as_slice().iter() {
        if r.used && old_addr >= r.start && old_end <= r.start.saturating_add(r.len) {
            owned = true;
            break;
        }
    }
    if !owned {
        return Err(-EFAULT);
    }

    if new_aligned <= old_aligned {
        if new_aligned < old_aligned {
            vm_free_region(t, old_addr + new_aligned, old_aligned - new_aligned);
        }
        return Ok(old_addr);
    }

    let mut hstart = 0u64;
    let mut hend = 0u64;
    if unsafe { sched_current_heap_bounds(&mut hstart, &mut hend) } == 0 || hend <= hstart {
        hend = t.brk_max;
    }

    let grow_start = old_addr.saturating_add(old_aligned);
    let grow_len = new_aligned - old_aligned;
    let grow_end = grow_start.saturating_add(grow_len);
    if grow_end <= hend {
        let mut conflict = false;
        for &r in t.vm_regions.as_slice().iter() {
            if !r.used { continue; }
            if vm_overlaps(grow_start, grow_len, r.start, r.len) {
                conflict = true;
                break;
            }
        }
        if !conflict {
            let mut extended = false;
            for r in t.vm_regions.as_mut_slice().iter_mut() {
                if r.used && r.start + r.len == grow_start {
                    r.len += grow_len;
                    extended = true;
                    break;
                }
            }
            if !extended {
                extended = vm_insert_region(t, grow_start, grow_len);
            }
            if extended {
                if unsafe { vm_map_user(grow_start as *mut u8, grow_len, 0) } != 0 {
                    return Err(-ENOMEM);
                }
                { let _smap = SmapGuard::new(); unsafe { core::ptr::write_bytes(grow_start as *mut u8, 0, grow_len as usize); } }
                return Ok(old_addr);
            }
        }
    }

    if (flags & MREMAP_MAYMOVE) == 0 {
        return Err(-ENOMEM);
    }

    let fixed = (flags & MREMAP_FIXED) != 0;
    let new_addr = vm_alloc_region(t, if fixed { new_addr_hint } else { 0 }, new_aligned, fixed, false)?;
    let copy_n = old_aligned.min(new_aligned) as usize;
    {
        let _smap = SmapGuard::new();
        unsafe {
            core::ptr::copy_nonoverlapping(old_addr as *const u8, new_addr as *mut u8, copy_n);
        }
    }
    vm_free_region(t, old_addr, old_aligned);
    Ok(new_addr)
}
