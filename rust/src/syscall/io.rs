use core::ffi::c_void;
use core::mem::size_of;

use crate::ffi::{
    ahci_read_sector, ahci_write_sector, free, inb, inl, insw, inw, kbd_head, kbd_lock,
    kbd_ring_buffer, kbd_tail, mouse_buttons, mouse_click_event, mouse_left_clicks,
    input_wait, mouse_pop_event, mouse_wheel, mouse_x, mouse_y, outb, outl, outsw, outw,
    rs_spin_lock_irqsave, rs_spin_unlock_irqrestore, sched_current_tgid, user_ptr_ok, user_ptr_ok_write,
    virtio_dma_register, virtio_hybrid_enum, virtio_hybrid_kick, virtio_hybrid_open,
    virtio_hybrid_read_cfg, virtio_hybrid_ready, virtio_hybrid_setup_queue, vm_map_mmio_user,
    vm_map_user, vm_virt_to_phys,
};

use super::errno::{EFAULT, EINVAL, EIO};
use crate::posix::current_is_root;
use super::uaccess::{
    alloc_page_aligned_zeroed, copy_bytes_from_user, copy_bytes_to_user, copy_from_user,
    write_to_user, SmapGuard, USER_BOUNCE_STACK_LEN,
};

const KBD_BUFFER_SIZE: i32 = 256;
const MMIO_MAX_LEN: u64 = 64 * 1024 * 1024;
const DMA_MAX_LEN: u64 = 16 * 1024 * 1024;

#[repr(C, packed)]
#[derive(Copy, Clone)]
struct PxMouse {
    x: u32,
    y: u32,
    buttons: u32,
}

#[repr(C, packed)]
#[derive(Copy, Clone)]
struct PxMouseEx {
    x: u32,
    y: u32,
    buttons: u32,
    wheel: i32,
    left_clicks: u32,
}

#[repr(C)]
#[derive(Copy, Clone)]
struct VirtioCfgReq {
    offset: u32,
    len: u32,
    buf_va: u64,
}

pub(crate) fn get_mouse(out_ptr: u64, mode: u64) -> i64 {
    if mode == 4 {
        if out_ptr == 0 || unsafe { user_ptr_ok_write(out_ptr, 24) == 0 } {
            return -1;
        }
        return unsafe { mouse_pop_event(out_ptr as *mut c_void) as i64 };
    }

    if mode == 3 {
        if out_ptr == 0 || unsafe { user_ptr_ok_write(out_ptr, size_of::<PxMouseEx>() as u64) == 0 } {
            return -1;
        }
        unsafe {
            let w = core::ptr::read_volatile(&raw const mouse_wheel);
            core::ptr::write_volatile(&raw mut mouse_wheel, 0);
            let lc = core::ptr::read_volatile(&raw const mouse_left_clicks);
            core::ptr::write_volatile(&raw mut mouse_left_clicks, 0);
            let m = PxMouseEx {
                x: mouse_x as u32,
                y: mouse_y as u32,
                buttons: mouse_buttons as u32,
                wheel: w,
                left_clicks: if lc > 0 { lc as u32 } else { 0 },
            };
            if !write_to_user(out_ptr, &m) {
                return -1;
            }
            return m.buttons as i64;
        }
    }

    if out_ptr == 0 || unsafe { user_ptr_ok_write(out_ptr, size_of::<PxMouse>() as u64) == 0 } {
        return -1;
    }
    unsafe {
        if mode == 1 {
            core::ptr::write_volatile(&raw mut mouse_click_event, 0);
            while core::ptr::read_volatile(&raw const mouse_click_event) == 0 {
                core::arch::asm!("hlt", options(nomem, nostack));
            }
            core::ptr::write_volatile(&raw mut mouse_click_event, 0);
        } else if mode == 2 {
            core::arch::asm!("hlt", options(nomem, nostack));
        }
        let m = PxMouse {
            x: mouse_x as u32,
            y: mouse_y as u32,
            buttons: mouse_buttons as u32,
        };
        if !write_to_user(out_ptr, &m) {
            return -1;
        }
        m.buttons as i64
    }
}

pub(crate) fn get_scancode(blocking: u64) -> i64 {
    loop {
        unsafe {
            let flags = rs_spin_lock_irqsave(&raw mut kbd_lock);
            let head = core::ptr::read_volatile(&raw const kbd_head);
            let tail = core::ptr::read_volatile(&raw const kbd_tail);
            if head != tail {
                let sc = kbd_ring_buffer[(tail as usize) % (KBD_BUFFER_SIZE as usize)];
                core::ptr::write_volatile(&raw mut kbd_tail, (tail + 1) % KBD_BUFFER_SIZE);
                rs_spin_unlock_irqrestore(&raw mut kbd_lock, flags);
                return sc as i64;
            }
            rs_spin_unlock_irqrestore(&raw mut kbd_lock, flags);
            if blocking == 0 {
                return -1;
            }
            core::arch::asm!("sti; hlt", options(nomem, nostack));
        }
    }
}

pub(crate) fn wait_input(timeout_ms: u64) -> i64 {
    unsafe { input_wait(timeout_ms) as i64 }
}

pub(crate) fn io_in(port: u16, width: u64) -> i64 {
    if !current_is_root() { return -1; }
    match width {
        1 => unsafe { inb(port) as i64 },
        2 => unsafe { inw(port) as i64 },
        4 => unsafe { inl(port) as i64 },
        _ => EINVAL,
    }
}

pub(crate) fn io_out(port: u16, width: u64, val: u64) -> i64 {
    if !current_is_root() { return -1; }
    match width {
        1 => unsafe { outb(port, val as u8) },
        2 => unsafe { outw(port, val as u16) },
        4 => unsafe { outl(port, val as u32) },
        _ => return EINVAL,
    }
    0
}

pub(crate) fn io_rep_sw(port: u16, buf_ptr: u64, words: usize, is_in: bool) -> i64 {
    if !current_is_root() { return -1; }
    let Some(bytes) = words.checked_mul(2) else {
        return EINVAL;
    };
    if bytes == 0 {
        return 0;
    }
    if buf_ptr == 0 || unsafe { (if is_in { user_ptr_ok_write(buf_ptr, bytes as u64) } else { user_ptr_ok(buf_ptr, bytes as u64) }) == 0 } {
        return EFAULT;
    }
    let mut kbuf = [0u8; USER_BOUNCE_STACK_LEN];
    let mut done_words = 0usize;
    while done_words < words {
        let chunk_words = (words - done_words).min(USER_BOUNCE_STACK_LEN / 2);
        let chunk_bytes = chunk_words * 2;
        let Some(uptr) = buf_ptr.checked_add((done_words * 2) as u64) else {
            return EFAULT;
        };
        if is_in {
            unsafe { insw(port, kbuf.as_mut_ptr() as *mut c_void, chunk_words) };
            if !copy_bytes_to_user(uptr, &kbuf[..chunk_bytes]) {
                return EFAULT;
            }
        } else {
            if !copy_bytes_from_user(uptr, &mut kbuf[..chunk_bytes]) {
                return EFAULT;
            }
            unsafe { outsw(port, kbuf.as_ptr() as *const c_void, chunk_words) };
        }
        done_words += chunk_words;
    }
    0
}

pub(crate) fn map_mmio(phys: u64, len: u64) -> i64 {
    if !current_is_root() { return 0; }
    if phys == 0 || len == 0 || len > MMIO_MAX_LEN {
        return 0;
    }
    if unsafe { vm_map_mmio_user(phys, len) } != 0 {
        return 0;
    }
    phys as i64
}

pub(crate) fn dma_alloc(len: u64) -> i64 {
    if !current_is_root() { return 0; }
    if len == 0 || len > DMA_MAX_LEN {
        return 0;
    }
    let Some((raw, aligned, sz)) = alloc_page_aligned_zeroed(len as usize) else {
        return 0;
    };
    if unsafe { vm_map_user(aligned as *mut u8, sz as u64, 0) } != 0 {
        unsafe { free(raw) };
        return 0;
    }
    let tgid = unsafe { sched_current_tgid() };
    unsafe { virtio_dma_register(tgid, aligned as u64, sz as u64) };
    aligned as u64 as i64
}

pub(crate) fn virt_to_phys(va: u64) -> i64 {
    if !current_is_root() { return 0; }
    if va == 0 {
        return 0;
    }
    unsafe { vm_virt_to_phys(va) as i64 }
}

pub(crate) fn blk_fallback(is_write: bool, lba: u64, buf_ptr: u64) -> i64 {
    if !current_is_root() { return -1; }
    if buf_ptr == 0 {
        return EFAULT;
    }
    let mut kbuf = [0u8; 512];
    if is_write {
        if !copy_bytes_from_user(buf_ptr, &mut kbuf) {
            return EFAULT;
        }
        let ok = unsafe { ahci_write_sector(lba, kbuf.as_ptr()) };
        if ok { 0 } else { EIO }
    } else {
        if unsafe { user_ptr_ok_write(buf_ptr, 512) == 0 } {
            return EFAULT;
        }
        let ok = unsafe { ahci_read_sector(lba, kbuf.as_mut_ptr()) };
        if !ok {
            return EIO;
        }
        if !copy_bytes_to_user(buf_ptr, &kbuf) {
            return EFAULT;
        }
        0
    }
}

pub(crate) fn vio_enum(index: u32, out_ptr: u64) -> i64 {
    if !current_is_root() { return -1; }
    if out_ptr == 0 || unsafe { user_ptr_ok_write(out_ptr, 32) == 0 } {
        return EFAULT;
    }
    unsafe { virtio_hybrid_enum(index, out_ptr as *mut c_void) as i64 }
}

pub(crate) fn vio_open(dev_id: u32, feat_lo: u32, feat_hi: u32) -> i64 {
    if !current_is_root() { return -1; }
    let tgid = unsafe { sched_current_tgid() };
    unsafe { virtio_hybrid_open(dev_id, feat_lo, feat_hi, tgid) as i64 }
}

pub(crate) fn vio_setup_queue(dev_id: u32, qidx: u16, out_ptr: u64) -> i64 {
    if !current_is_root() { return -1; }
    if out_ptr == 0 || unsafe { user_ptr_ok_write(out_ptr, 32) == 0 } {
        return EFAULT;
    }
    let tgid = unsafe { sched_current_tgid() };
    let _smap = SmapGuard::new();
    unsafe { virtio_hybrid_setup_queue(dev_id, qidx, out_ptr as *mut c_void, tgid) as i64 }
}

pub(crate) fn vio_ready(dev_id: u32, ok: u32) -> i64 {
    if !current_is_root() { return -1; }
    let tgid = unsafe { sched_current_tgid() };
    unsafe { virtio_hybrid_ready(dev_id, ok, tgid) as i64 }
}

pub(crate) fn vio_kick(dev_id: u32, qidx: u16, flags: u32) -> i64 {
    if !current_is_root() { return -1; }
    let tgid = unsafe { sched_current_tgid() };
    unsafe { virtio_hybrid_kick(dev_id, qidx, flags, tgid) as i64 }
}

pub(crate) fn vio_dev_cfg(dev_id: u32, req_ptr: u64) -> i64 {
    if !current_is_root() { return -1; }
    let Some(req) = copy_from_user::<VirtioCfgReq>(req_ptr) else {
        return EFAULT;
    };
    if req.len == 0 || req.len > 256 || req.buf_va == 0 {
        return EFAULT;
    }
    let mut kbuf = [0u8; 256];
    let rc = unsafe { virtio_hybrid_read_cfg(dev_id, req.offset, req.len, kbuf.as_mut_ptr() as *mut c_void) };
    if rc == 0 && !copy_bytes_to_user(req.buf_va, &kbuf[..req.len as usize]) {
        return EFAULT;
    }
    rc as i64
}
