#[path = "posix.rs"]
pub mod posix;

use core::ffi::c_void;
use core::mem::size_of;

use crate::ext4;
use crate::ext4::types::Ext4DirItem;
use crate::ffi::{
    drawArc, drawChord, drawEllipse, drawLine, drawPie, drawRect, drawRoundedRect, fillEllipse,
    fillRoundedRect, fillScreen, kbd_head, kbd_lock, kbd_ring_buffer, kbd_tail, kbd_wait_char,
    measure_text, mouse_buttons, mouse_click_event, mouse_x, mouse_y, printf, px_spawn,
    px_spawn_args, px_wait, sched_get_cpu_task_count, sched_get_cpu_ticks, sched_get_total_ticks,
    sched_snapshot_tasks, sched_yield, smp_cpu_count, rs_spin_lock_irqsave, rs_spin_unlock_irqrestore,
    swapBuffers, sys_reset, sys_shutdown, user_ptr_ok, virtual_framebuffer, vm_map_user,
};
use crate::sync::IrqSpinlock;

pub mod num {
    pub const SYS_EXIT: u64 = 0;
    pub const SYS_WRITE: u64 = 1;
    pub const SYS_GETKEY: u64 = 2;
    pub const SYS_CLEAR: u64 = 3;
    pub const SYS_DRAW_RECT: u64 = 4;
    pub const SYS_DRAW_LINE: u64 = 5;
    pub const SYS_SWAP: u64 = 6;
    pub const SYS_GET_MOUSE: u64 = 7;
    pub const SYS_DRAW_TEXT: u64 = 8;
    pub const SYS_DRAW_ELLIPSE: u64 = 9;
    pub const SYS_MEASURE_TEXT: u64 = 10;
    pub const SYS_DRAW_ROUND_RECT: u64 = 11;
    pub const SYS_DRAW_ARC: u64 = 12;
    pub const SYS_DRAW_PIE: u64 = 13;
    pub const SYS_DRAW_CHORD: u64 = 14;
    pub const SYS_FILL_ELLIPSE: u64 = 15;
    pub const SYS_FILL_ROUND_RECT: u64 = 16;
    pub const SYS_YIELD: u64 = 17;
    pub const SYS_GET_TICKS: u64 = 18;
    pub const SYS_GET_SCANCODE: u64 = 19;
    pub const SYS_FS_READ: u64 = 20;
    pub const SYS_FS_WRITE: u64 = 21;
    pub const SYS_FS_MKDIR: u64 = 22;
    pub const SYS_FS_IS_DIR: u64 = 23;
    pub const SYS_FS_LIST: u64 = 24;
    pub const SYS_FS_MKFS: u64 = 25;
    pub const SYS_SPAWN: u64 = 26;
    pub const SYS_WAIT: u64 = 27;
    pub const SYS_PS: u64 = 28;
    pub const SYS_CORES: u64 = 29;
    pub const SYS_REBOOT: u64 = 30;
    pub const SYS_SHUTDOWN: u64 = 31;
    pub const SYS_FS_REMOVE: u64 = 32;
    pub const SYS_MAP_FB: u64 = 33;
    pub const SYS_FB_FLUSH: u64 = 34;
    pub const SYS_SHM_ALLOC: u64 = 35;
    pub const SYS_SHM_MAP: u64 = 36;
    pub const SYS_OUT_BEGIN: u64 = 37;
}

const MAX_TASKS: u64 = 32;
const TASK_INFO_SIZE: u64 = 96; // sizeof(task_info_t) из sched.h

const OUT_LINE_H: i32 = 20;
const KBD_BUFFER_SIZE: i32 = 256;
const SHM_SLOTS: usize = 8;
const SHM_SIZE: usize = 512 * 1024;

#[repr(C, packed)]
#[derive(Copy, Clone)]
struct PxMouse {
    x: u32,
    y: u32,
    buttons: u32,
}

#[repr(C, packed)]
#[derive(Copy, Clone)]
struct PxTextArgs {
    text: u64,
    x: u32,
    y: u32,
    r: u8,
    g: u8,
    b: u8,
    a: u8,
}

#[repr(C, packed)]
#[derive(Copy, Clone)]
struct PxRoundRectArgs {
    x: u32,
    y: u32,
    w: u32,
    h: u32,
    x_radius: u32,
    y_radius: u32,
    mode: u32,
    r: u8,
    g: u8,
    b: u8,
    a: u8,
}

#[repr(C, packed)]
#[derive(Copy, Clone)]
struct PxArcArgs {
    x: u32,
    y: u32,
    w: u32,
    h: u32,
    start_angle: i32,
    span_angle: i32,
    r: u8,
    g: u8,
    b: u8,
    a: u8,
}

#[repr(C, packed)]
#[derive(Copy, Clone)]
struct PxGfxArgs {
    a: u32,
    b: u32,
    c: u32,
    d: u32,
    r: u8,
    g: u8,
    bl: u8,
    al: u8,
}

#[repr(C, packed)]
#[derive(Copy, Clone)]
struct PxCpuInfo {
    cpu_id: u32,
    task_count: u32,
    ticks: u64,
}

struct OutState {
    x0: i32,
    y0: i32,
    cx: i32,
    line: i32,
}

static OUT_LOCK: IrqSpinlock<OutState> = IrqSpinlock::new(OutState {
    x0: 15,
    y0: 40,
    cx: 15,
    line: 0,
});

#[repr(C, align(4096))]
struct ShmPool {
    slots: [[u8; SHM_SIZE]; SHM_SLOTS],
    used: [bool; SHM_SLOTS],
}

static SHM_LOCK: IrqSpinlock<ShmPool> = IrqSpinlock::new(ShmPool {
    slots: [[0; SHM_SIZE]; SHM_SLOTS],
    used: [false; SHM_SLOTS],
});

// ---------------------------------------------------------------------------
// Безопасные обёртки для работы с памятью user-space (Ring 3 -> Ring 0)
// ---------------------------------------------------------------------------

fn copy_from_user<T: Copy>(uptr: u64) -> Option<T> {
    if uptr == 0 || unsafe { user_ptr_ok(uptr, size_of::<T>() as u64) == 0 } {
        return None;
    }
    Some(unsafe { core::ptr::read_unaligned(uptr as *const T) })
}

fn write_to_user<T: Copy>(uptr: u64, val: &T) -> bool {
    if uptr == 0 || unsafe { user_ptr_ok(uptr, size_of::<T>() as u64) == 0 } {
        return false;
    }
    unsafe {
        core::ptr::write_unaligned(uptr as *mut T, *val);
    }
    true
}

fn user_bytes_slice<'a>(uptr: u64, len: u64) -> Option<&'a [u8]> {
    if len == 0 {
        return Some(&[]);
    }
    if uptr == 0 || unsafe { user_ptr_ok(uptr, len) == 0 } {
        return None;
    }
    let len_usize = usize::try_from(len).ok()?;
    Some(unsafe { core::slice::from_raw_parts(uptr as *const u8, len_usize) })
}

fn user_bytes_slice_mut<'a>(uptr: u64, len: u64) -> Option<&'a mut [u8]> {
    if len == 0 {
        return Some(&mut []);
    }
    if uptr == 0 || unsafe { user_ptr_ok(uptr, len) == 0 } {
        return None;
    }
    let len_usize = usize::try_from(len).ok()?;
    Some(unsafe { core::slice::from_raw_parts_mut(uptr as *mut u8, len_usize) })
}

fn copy_user_cstr<'a>(uptr: u64, dst: &'a mut [u8]) -> Option<&'a str> {
    if uptr == 0 || dst.is_empty() {
        return None;
    }
    let max = dst.len() - 1;
    let mut i = 0usize;
    while i < max {
        let addr = uptr.checked_add(i as u64)?;
        if unsafe { user_ptr_ok(addr, 1) == 0 } {
            return None;
        }
        let b = unsafe { *(addr as *const u8) };
        dst[i] = b;
        if b == 0 {
            return core::str::from_utf8(&dst[..i]).ok();
        }
        i += 1;
    }
    None
}

fn copy_user_cstr_truncate(uptr: u64, dst: &mut [u8]) -> usize {
    if uptr == 0 || dst.is_empty() {
        return 0;
    }
    let max = dst.len() - 1;
    let mut len = 0usize;
    while len < max {
        let Some(addr) = uptr.checked_add(len as u64) else {
            break;
        };
        if unsafe { user_ptr_ok(addr, 1) == 0 } {
            break;
        }
        let b = unsafe { *(addr as *const u8) };
        dst[len] = b;
        if b == 0 {
            return len;
        }
        len += 1;
    }
    dst[len] = 0;
    len
}

// ---------------------------------------------------------------------------
// Внутренние хелперы вывода
// ---------------------------------------------------------------------------

fn out_flush(out: &mut OutState, seg: &mut [u8; 96], k: &mut usize) {
    if *k == 0 {
        return;
    }
    seg[*k] = 0;
    unsafe {
        printf(
            seg.as_ptr(),
            out.cx,
            out.y0 + out.line * OUT_LINE_H,
            255,
            255,
            255,
            255,
        );
        out.cx += measure_text(seg.as_ptr()) as i32;
    }
    *k = 0;
}

#[no_mangle]
pub extern "C" fn sys_out_begin(x: i32, y: i32) {
    let mut out = OUT_LOCK.lock();
    out.x0 = x;
    out.y0 = if y < 24 { 24 } else { y };
    out.cx = x;
    out.line = 0;
}

#[no_mangle]
pub extern "C" fn sys_out_lines() -> i32 {
    let out = OUT_LOCK.lock();
    out.line + i32::from(out.cx > out.x0)
}

pub(crate) fn sys_write(s_ptr: u64, n: u64) -> i64 {
    let Some(bytes) = user_bytes_slice(s_ptr, n) else {
        return -1;
    };
    {
        let mut out = OUT_LOCK.lock();
        let mut seg = [0u8; 96];
        let mut k = 0usize;

        for &b in bytes {
            if b == b'\n' {
                out_flush(&mut out, &mut seg, &mut k);
                out.cx = out.x0;
                out.line += 1;
            } else if b >= 32 {
                seg[k] = b;
                k += 1;
                if k == seg.len() - 1 {
                    out_flush(&mut out, &mut seg, &mut k);
                }
            }
        }
        out_flush(&mut out, &mut seg, &mut k);
    }
    unsafe { swapBuffers(0) };
    n as i64
}

fn sys_clear() -> i64 {
    unsafe { fillScreen(0, 0, 0, 255) };
    {
        let mut out = OUT_LOCK.lock();
        out.x0 = 15;
        out.y0 = 20;
        out.cx = 15;
        out.line = 0;
    }
    unsafe { swapBuffers(0) };
    0
}

#[no_mangle]
pub extern "C" fn syscall_dispatch(num_id: u64, a1: u64, a2: u64, a3: u64) -> i64 {
    // Снимаем SMAP (бит 21 CR4), если он включён, как в исходном syscall.c
    unsafe {
        let cr4: u64;
        core::arch::asm!("mov {}, cr4", out(reg) cr4, options(nomem, nostack));
        if (cr4 & (1u64 << 21)) != 0 {
            core::arch::asm!("mov cr4, {}", in(reg) (cr4 & !(1u64 << 21)), options(nomem, nostack));
        }
    }

    match num_id {
        num::SYS_WRITE => sys_write(a1, a2),
        num::SYS_GETKEY => unsafe { kbd_wait_char() as i64 },
        num::SYS_CLEAR => {
            if a1 == 1 {
                sys_out_begin(a2 as i32, a3 as i32);
                0
            } else {
                sys_clear()
            }
        }
        num::SYS_DRAW_RECT => {
            let Some(p) = copy_from_user::<PxGfxArgs>(a1) else {
                return -1;
            };
            unsafe { drawRect(p.a, p.b, p.c, p.d, p.r, p.g, p.bl, p.al) };
            0
        }
        num::SYS_SWAP => {
            unsafe { swapBuffers(0) };
            0
        }
        num::SYS_GET_MOUSE => {
            if a1 == 0 || unsafe { user_ptr_ok(a1, size_of::<PxMouse>() as u64) == 0 } {
                return -1;
            }
            unsafe {
                if a2 == 1 {
                    core::ptr::write_volatile(&raw mut mouse_click_event, 0);
                    while core::ptr::read_volatile(&raw const mouse_click_event) == 0 {
                        core::arch::asm!("hlt", options(nomem, nostack));
                    }
                    core::ptr::write_volatile(&raw mut mouse_click_event, 0);
                } else if a2 == 2 {
                    core::arch::asm!("hlt", options(nomem, nostack));
                }
                let m = PxMouse {
                    x: mouse_x as u32,
                    y: mouse_y as u32,
                    buttons: mouse_buttons as u32,
                };
                if !write_to_user(a1, &m) {
                    return -1;
                }
                m.buttons as i64
            }
        }
        num::SYS_DRAW_TEXT => {
            let Some(p) = copy_from_user::<PxTextArgs>(a1) else {
                return -1;
            };
            if p.text == 0 {
                return -1;
            }
            let mut buf = [0u8; 256];
            copy_user_cstr_truncate(p.text, &mut buf);
            unsafe { printf(buf.as_ptr(), p.x as i32, p.y as i32, p.r, p.g, p.b, p.a) };
            0
        }
        num::SYS_DRAW_LINE => {
            let Some(p) = copy_from_user::<PxGfxArgs>(a1) else {
                return -1;
            };
            unsafe {
                drawLine(p.a as i32, p.b as i32, p.c as i32, p.d as i32, p.r, p.g, p.bl, p.al);
            }
            0
        }
        num::SYS_DRAW_ELLIPSE => {
            let Some(p) = copy_from_user::<PxGfxArgs>(a1) else {
                return -1;
            };
            unsafe {
                drawEllipse(p.a as i32, p.b as i32, p.c as i32, p.d as i32, p.r, p.g, p.bl, p.al);
            }
            0
        }
        num::SYS_MEASURE_TEXT => {
            if a1 == 0 {
                return 0;
            }
            let mut buf = [0u8; 256];
            copy_user_cstr_truncate(a1, &mut buf);
            unsafe { measure_text(buf.as_ptr()) as i64 }
        }
        num::SYS_DRAW_ROUND_RECT => {
            let Some(p) = copy_from_user::<PxRoundRectArgs>(a1) else {
                return -1;
            };
            unsafe {
                drawRoundedRect(
                    p.x as i32, p.y as i32, p.w as i32, p.h as i32, p.x_radius as i32,
                    p.y_radius as i32, p.mode as i32, p.r, p.g, p.b, p.a,
                );
            }
            0
        }
        num::SYS_DRAW_ARC => {
            let Some(p) = copy_from_user::<PxArcArgs>(a1) else {
                return -1;
            };
            unsafe {
                drawArc(
                    p.x as i32, p.y as i32, p.w as i32, p.h as i32, p.start_angle, p.span_angle,
                    p.r, p.g, p.b, p.a,
                );
            }
            0
        }
        num::SYS_DRAW_PIE => {
            let Some(p) = copy_from_user::<PxArcArgs>(a1) else {
                return -1;
            };
            unsafe {
                drawPie(
                    p.x as i32, p.y as i32, p.w as i32, p.h as i32, p.start_angle, p.span_angle,
                    p.r, p.g, p.b, p.a,
                );
            }
            0
        }
        num::SYS_DRAW_CHORD => {
            let Some(p) = copy_from_user::<PxArcArgs>(a1) else {
                return -1;
            };
            unsafe {
                drawChord(
                    p.x as i32, p.y as i32, p.w as i32, p.h as i32, p.start_angle, p.span_angle,
                    p.r, p.g, p.b, p.a,
                );
            }
            0
        }
        num::SYS_FILL_ELLIPSE => {
            let Some(p) = copy_from_user::<PxGfxArgs>(a1) else {
                return -1;
            };
            unsafe {
                fillEllipse(p.a as i32, p.b as i32, p.c as i32, p.d as i32, p.r, p.g, p.bl, p.al);
            }
            0
        }
        num::SYS_FILL_ROUND_RECT => {
            let Some(p) = copy_from_user::<PxRoundRectArgs>(a1) else {
                return -1;
            };
            unsafe {
                fillRoundedRect(
                    p.x as i32, p.y as i32, p.w as i32, p.h as i32, p.x_radius as i32,
                    p.y_radius as i32, p.mode as i32, p.r, p.g, p.b, p.a,
                );
            }
            0
        }
        num::SYS_YIELD => {
            unsafe { sched_yield() };
            0
        }
        num::SYS_GET_TICKS => unsafe { sched_get_total_ticks() as i64 },
        num::SYS_GET_SCANCODE => loop {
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
                if a1 == 0 {
                    return -1;
                }
                core::arch::asm!("sti; hlt", options(nomem, nostack));
            }
        },
        num::SYS_FS_READ => {
            let mut path_buf = [0u8; 300];
            let Some(path) = copy_user_cstr(a1, &mut path_buf) else {
                return -1;
            };
            let Some(out) = user_bytes_slice_mut(a2, a3) else {
                return -1;
            };
            ext4::ext4_read_file_to_buffer(path, out) as i64
        }
        num::SYS_FS_WRITE => {
            let mut path_buf = [0u8; 300];
            let Some(path) = copy_user_cstr(a1, &mut path_buf) else {
                return -1;
            };
            let Some(data) = user_bytes_slice(a2, a3) else {
                return -1;
            };
            let (dir, name) = ext4::ext4_split_path(path);
            ext4::ext4_create_file(dir, name, ext4::EXT4_MODE_FILE, data) as i64
        }
        num::SYS_FS_MKDIR => {
            let mut path_buf = [0u8; 300];
            let Some(path) = copy_user_cstr(a1, &mut path_buf) else {
                return -1;
            };
            let (dir, name) = ext4::ext4_split_path(path);
            ext4::ext4_create_dir(dir, name) as i64
        }
        num::SYS_FS_IS_DIR => {
            let mut path_buf = [0u8; 300];
            let Some(path) = copy_user_cstr(a1, &mut path_buf) else {
                return -1;
            };
            i64::from(ext4::ext4_is_dir(path))
        }
        num::SYS_FS_LIST => {
            let mut path_buf = [0u8; 300];
            let Some(path) = copy_user_cstr(a1, &mut path_buf) else {
                return -1;
            };
            if a3 > 256 {
                return -1;
            }
            let Some(total_bytes) = a3.checked_mul(size_of::<Ext4DirItem>() as u64) else {
                return -1;
            };
            if total_bytes > 0 && (a2 == 0 || unsafe { user_ptr_ok(a2, total_bytes) == 0 }) {
                return -1;
            }
            let out = unsafe {
                core::slice::from_raw_parts_mut(a2 as *mut Ext4DirItem, a3 as usize)
            };
            ext4::ext4_list_dir(path, out) as i64
        }
        num::SYS_FS_MKFS => {
            ext4::mkfs_ext4();
            0
        }
        num::SYS_SPAWN => {
            let mut path_buf = [0u8; 300];
            if copy_user_cstr(a1, &mut path_buf).is_none() {
                return -1;
            }
            if a2 != 0 {
                let mut args_buf = [0u8; 512];
                if copy_user_cstr(a2, &mut args_buf).is_none() {
                    return -1;
                }
                unsafe { px_spawn_args(path_buf.as_ptr(), args_buf.as_ptr()) as i64 }
            } else {
                unsafe { px_spawn(path_buf.as_ptr()) as i64 }
            }
        }
        num::SYS_WAIT => unsafe { px_wait(a1 as i32) as i64 },
        num::SYS_PS => {
            if a2 > MAX_TASKS {
                return -1;
            }
            let Some(bytes) = a2.checked_mul(TASK_INFO_SIZE) else {
                return -1;
            };
            if bytes > 0 && (a1 == 0 || unsafe { user_ptr_ok(a1, bytes) == 0 }) {
                return -1;
            }
            unsafe { sched_snapshot_tasks(a1 as *mut c_void, a2 as i32) as i64 }
        }
        num::SYS_CORES => {
            let cpu_cnt = unsafe { smp_cpu_count() }.max(0) as u64;
            let n = cpu_cnt.min(a2);
            let Some(bytes) = n.checked_mul(size_of::<PxCpuInfo>() as u64) else {
                return -1;
            };
            if bytes > 0 && (a1 == 0 || unsafe { user_ptr_ok(a1, bytes) == 0 }) {
                return -1;
            }
            for c in 0..(n as usize) {
                let info = PxCpuInfo {
                    cpu_id: c as u32,
                    task_count: unsafe { sched_get_cpu_task_count(c as i32) as u32 },
                    ticks: unsafe { sched_get_cpu_ticks(c as i32) },
                };
                let dst = a1 + (c * size_of::<PxCpuInfo>()) as u64;
                let _ = write_to_user(dst, &info);
            }
            n as i64
        }
        num::SYS_REBOOT => {
            unsafe { sys_reset() };
            0
        }
        num::SYS_SHUTDOWN => {
            unsafe { sys_shutdown() };
            0
        }
        num::SYS_FS_REMOVE => {
            let mut path_buf = [0u8; 300];
            let Some(path) = copy_user_cstr(a1, &mut path_buf) else {
                return -1;
            };
            ext4::ext4_remove(path) as i64
        }
        num::SYS_MAP_FB => unsafe {
            if virtual_framebuffer.is_null() {
                return 0;
            }
            if vm_map_user(virtual_framebuffer, 1920 * 1080 * 4, 0) != 0 {
                return 0;
            }
            virtual_framebuffer as u64 as i64
        },
        num::SYS_FB_FLUSH => {
            unsafe { swapBuffers(0) };
            0
        }
        num::SYS_SHM_ALLOC => {
            if a1 == 0 || a1 > SHM_SIZE as u64 {
                return -1;
            }
            let mut shm = SHM_LOCK.lock();
            for i in 0..SHM_SLOTS {
                if !shm.used[i] {
                    let ptr = shm.slots[i].as_mut_ptr();
                    if unsafe { vm_map_user(ptr, SHM_SIZE as u64, 0) } != 0 {
                        return -1;
                    }
                    shm.used[i] = true;
                    return i as i64;
                }
            }
            -1
        }
        num::SYS_SHM_MAP => {
            if a1 >= SHM_SLOTS as u64 {
                return 0;
            }
            let mut shm = SHM_LOCK.lock();
            let idx = a1 as usize;
            if !shm.used[idx] {
                return 0;
            }
            let ptr = shm.slots[idx].as_mut_ptr();
            if unsafe { vm_map_user(ptr, SHM_SIZE as u64, 0) } != 0 {
                return 0;
            }
            ptr as u64 as i64
        }
        num::SYS_OUT_BEGIN => {
            sys_out_begin(a1 as i32, a2 as i32);
            0
        }
        _ => -1,
    }
}
