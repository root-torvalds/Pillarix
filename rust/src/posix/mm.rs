use crate::ffi::sched_current_heap_bounds;
use super::constants::*;
use super::types::*;

pub(in crate::posix) fn vm_overlaps(a_start: u64, a_len: u64, b_start: u64, b_len: u64) -> bool {
    let a_end = a_start.saturating_add(a_len);
    let b_end = b_start.saturating_add(b_len);
    a_start < b_end && b_start < a_end
}

pub(in crate::posix) fn vm_alloc_region(t: &mut TaskPosix, hint: u64, len: u64, fixed: bool) -> Result<u64, i64> {
    let mut hstart = 0u64;
    let mut hend = 0u64;
    if unsafe { sched_current_heap_bounds(&mut hstart, &mut hend) } == 0 || hend <= hstart {
        hstart = t.brk_min;
        hend = t.brk_max;
    }
    let floor = t.brk_max.max(hstart);
    if hend <= floor || len > (hend - floor) {
        return Err(-ENOMEM);
    }

    if fixed {
        if (hint & 4095) != 0 || hint < floor || hint.saturating_add(len) > hend {
            return Err(-EINVAL);
        }
        let end = hint + len;
        for i in 0..MAX_VM_REGIONS {
            if !t.vm_regions[i].used { continue; }
            let r = t.vm_regions[i];
            if !vm_overlaps(r.start, r.len, hint, len) { continue; }
            let r_end = r.start + r.len;
            if r.start >= hint && r_end <= end {
                t.vm_regions[i].used = false;
            } else if r.start < hint && r_end > end {
                t.vm_regions[i].len = hint - r.start;
                for j in 0..MAX_VM_REGIONS {
                    if !t.vm_regions[j].used {
                        t.vm_regions[j] = VmRegion { used: true, start: end, len: r_end - end };
                        break;
                    }
                }
            } else if r.start < hint {
                t.vm_regions[i].len = hint - r.start;
            } else {
                t.vm_regions[i].start = end;
                t.vm_regions[i].len = r_end - end;
            }
        }
        for i in 0..MAX_VM_REGIONS {
            if !t.vm_regions[i].used {
                t.vm_regions[i] = VmRegion { used: true, start: hint, len };
                unsafe { core::ptr::write_bytes(hint as *mut u8, 0, len as usize); }
                return Ok(hint);
            }
        }
        return Err(-ENOMEM);
    }

    let mut cand = floor;
    loop {
        if cand.saturating_add(len) > hend {
            return Err(-ENOMEM);
        }
        let mut conflict_end = 0u64;
        for i in 0..MAX_VM_REGIONS {
            if !t.vm_regions[i].used { continue; }
            let r = t.vm_regions[i];
            if vm_overlaps(cand, len, r.start, r.len) {
                let re = r.start + r.len;
                if re > conflict_end { conflict_end = re; }
            }
        }
        if conflict_end == 0 {
            for i in 0..MAX_VM_REGIONS {
                if !t.vm_regions[i].used {
                    t.vm_regions[i] = VmRegion { used: true, start: cand, len };
                    unsafe { core::ptr::write_bytes(cand as *mut u8, 0, len as usize); }
                    return Ok(cand);
                }
            }
            return Err(-ENOMEM);
        }
        cand = (conflict_end + 4095) & !4095;
    }
}

pub(in crate::posix) fn vm_free_region(t: &mut TaskPosix, addr: u64, len: u64) -> i64 {
    if (addr & 4095) != 0 || len == 0 {
        return -EINVAL;
    }
    let aligned_len = (len + 4095) & !4095;
    let end = addr.saturating_add(aligned_len);
    for i in 0..MAX_VM_REGIONS {
        if !t.vm_regions[i].used { continue; }
        let r = t.vm_regions[i];
        if !vm_overlaps(r.start, r.len, addr, aligned_len) { continue; }
        let r_end = r.start + r.len;
        if r.start >= addr && r_end <= end {
            t.vm_regions[i].used = false;
        } else if r.start < addr && r_end > end {
            t.vm_regions[i].len = addr - r.start;
            for j in 0..MAX_VM_REGIONS {
                if !t.vm_regions[j].used {
                    t.vm_regions[j] = VmRegion { used: true, start: end, len: r_end - end };
                    break;
                }
            }
        } else if r.start < addr {
            t.vm_regions[i].len = addr - r.start;
        } else {
            t.vm_regions[i].start = end;
            t.vm_regions[i].len = r_end - end;
        }
    }
    0
}

