pub use crate::posix;

use core::ffi::c_void;
use core::mem::size_of;

use crate::ext4;
use crate::ext4::types::Ext4DirItem;
use crate::svc::{self, SvcMsg, SvcReply, SvcReq};
use crate::ffi::{
    drawArc, drawChord, drawEllipse, drawLine, drawPie, drawRect, drawRoundedRect, fillEllipse,
    fillRoundedRect, fillScreen, kbd_head, kbd_lock, kbd_ring_buffer, kbd_tail, kbd_wait_char,
    free, malloc, measure_text, mouse_buttons, mouse_click_event, mouse_left_clicks, mouse_pop_event, mouse_wheel, mouse_x, mouse_y, printf, px_spawn,
    px_spawn_args, px_spawn_async, px_wait, sched_get_cpu_task_count, sched_get_cpu_ticks, sched_get_total_ticks,
    sched_block_current_until, sched_prepare_block_current, sched_snapshot_tasks, sched_yield, smp_cpu_count, rs_spin_lock_irqsave, rs_spin_unlock_irqrestore,
    ahci_read_sector, ahci_write_sector, inb, inl, insw, inw, outb, outl, outsw, outw,
    sched_current_tgid, swapBuffers, swapBuffersRect, sys_reset, sys_shutdown, g_screen_h, g_screen_w,
    user_ptr_ok, virtual_framebuffer, virtio_dma_register, virtio_hybrid_enum, virtio_hybrid_kick,
    virtio_hybrid_open, virtio_hybrid_read_cfg, virtio_hybrid_ready, virtio_hybrid_setup_queue,
    vm_map_mmio_user, vm_map_user, vm_virt_to_phys,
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
    pub const SYS_OUT_CAPTURE: u64 = 38;
    pub const SYS_FB_FLUSH_RECT: u64 = 39;
    pub const SYS_SLEEP_MS: u64 = 40;
    pub const SYS_SCREEN_INFO: u64 = 41;
    pub const SYS_SPAWN_ASYNC: u64 = 42;
    pub const SYS_IO_IN: u64 = 43;
    pub const SYS_IO_OUT: u64 = 44;
    pub const SYS_IO_REP_INSW: u64 = 45;
    pub const SYS_IO_REP_OUTSW: u64 = 46;
    pub const SYS_MAP_MMIO: u64 = 47;
    pub const SYS_DMA_ALLOC: u64 = 48;
    pub const SYS_VIRT_TO_PHYS: u64 = 49;
    pub const SYS_BLK_FALLBACK: u64 = 50;
    pub const SYS_VIO_ENUM: u64 = 51;
    pub const SYS_VIO_OPEN: u64 = 52;
    pub const SYS_VIO_SETUP_QUEUE: u64 = 53;
    pub const SYS_VIO_READY: u64 = 54;
    pub const SYS_VIO_KICK: u64 = 55;
    pub const SYS_VIO_DEV_CFG: u64 = 56;
    pub const SYS_SVC_REGISTER: u64 = 57;
    pub const SYS_SVC_CALL: u64 = 58;
    pub const SYS_SVC_RECV: u64 = 59;
    pub const SYS_SVC_REPLY: u64 = 60;
    pub const SYS_SVC_EXISTS: u64 = 61;
}

const MAX_TASKS: u64 = 128;
const TASK_INFO_SIZE: u64 = 96; // sizeof(task_info_t) из sched.h

const OUT_LINE_H: i32 = 20;
const KBD_BUFFER_SIZE: i32 = 256;
const SHM_SLOTS: usize = 64;
const SHM_MAX_SIZE: usize = 16 * 1024 * 1024;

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

struct CaptureState {
    enabled: bool,
    len: usize,
    buf: [u8; 32768],
}

static CAPTURE_LOCK: IrqSpinlock<CaptureState> = IrqSpinlock::new(CaptureState {
    enabled: false,
    len: 0,
    buf: [0; 32768],
});

struct TtyInState {
    head: usize,
    tail: usize,
    buf: [u8; 256],
}

static TTY_IN_LOCK: IrqSpinlock<TtyInState> = IrqSpinlock::new(TtyInState {
    head: 0,
    tail: 0,
    buf: [0; 256],
});

pub(crate) fn tty_capture_active() -> bool {
    CAPTURE_LOCK.lock().enabled
}

pub(crate) fn tty_in_read_byte() -> Option<u8> {
    let mut tty = TTY_IN_LOCK.lock();
    if tty.head == tty.tail {
        return None;
    }
    let b = tty.buf[tty.tail];
    tty.tail = (tty.tail + 1) % tty.buf.len();
    Some(b)
}

struct OutState {
    x0: i32,
    y0: i32,
    cx: i32,
    line: i32,
    fg: (u8, u8, u8),
    bg: (u8, u8, u8),
    invert: bool,
    esc_state: u8,
    esc_len: usize,
    esc_buf: [u8; 32],
}

static OUT_LOCK: IrqSpinlock<OutState> = IrqSpinlock::new(OutState {
    x0: 15,
    y0: 40,
    cx: 15,
    line: 0,
    fg: (255, 255, 255),
    bg: (0, 0, 0),
    invert: false,
    esc_state: 0,
    esc_len: 0,
    esc_buf: [0; 32],
});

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
    slots: [ShmSlot { used: false, raw_ptr: 0, aligned_ptr: 0, size: 0 }; SHM_SLOTS],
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

fn ansi_color(idx: u8, bright: bool) -> (u8, u8, u8) {
    match (idx, bright) {
        (0, false) => (0, 0, 0),
        (1, false) => (205, 58, 68),
        (2, false) => (46, 204, 113),
        (3, false) => (235, 185, 65),
        (4, false) => (61, 148, 235),
        (5, false) => (185, 105, 225),
        (6, false) => (72, 200, 210),
        (7, false) => (230, 234, 240),
        (0, true)  => (120, 130, 145),
        (1, true)  => (255, 95, 105),
        (2, true)  => (80, 250, 123),
        (3, true)  => (255, 220, 100),
        (4, true)  => (100, 190, 255),
        (5, true)  => (220, 145, 255),
        (6, true)  => (115, 235, 245),
        _          => (255, 255, 255),
    }
}

fn out_flush(out: &mut OutState, seg: &mut [u8; 96], k: &mut usize) {
    if *k == 0 {
        return;
    }
    seg[*k] = 0;
    let (fg, bg) = if out.invert { (out.bg, out.fg) } else { (out.fg, out.bg) };
    let py = out.y0 + out.line * OUT_LINE_H;
    if py >= 16 && py < 1080 {
        unsafe {
            let w = measure_text(seg.as_ptr()) as i32;
            if w > 0 && out.cx >= 0 && out.cx < 1920 {
                drawRect(out.cx as u32, (py - 15) as u32, w as u32, OUT_LINE_H as u32, bg.0, bg.1, bg.2, 255);
            }
            printf(seg.as_ptr(), out.cx, py, fg.0, fg.1, fg.2, 255);
            out.cx += w;
        }
    }
    *k = 0;
}

fn out_handle_csi(out: &mut OutState, cmd: u8) {
    let mut nums = [0i32; 8];
    let mut cnt = 0usize;
    let mut cur = 0i32;
    let mut has_num = false;
    let mut i = 0usize;
    if out.esc_len > 0 && out.esc_buf[0] == b'?' {
        // Приватные режимы вроде ?25l / ?25h (скрыть/показать курсор) игнорируем
        return;
    }
    while i < out.esc_len {
        let ch = out.esc_buf[i];
        if ch >= b'0' && ch <= b'9' {
            cur = cur * 10 + (ch - b'0') as i32;
            has_num = true;
        } else if ch == b';' {
            if cnt < nums.len() {
                nums[cnt] = if has_num { cur } else { 0 };
                cnt += 1;
            }
            cur = 0;
            has_num = false;
        }
        i += 1;
    }
    if has_num || cnt > 0 {
        if cnt < nums.len() {
            nums[cnt] = if has_num { cur } else { 0 };
            cnt += 1;
        }
    }

    match cmd {
        b'J' => {
            let mode = if cnt > 0 { nums[0] } else { 0 };
            if mode == 2 {
                unsafe { fillScreen(0, 0, 0, 255) };
                out.cx = out.x0;
                out.line = 0;
            }
        }
        b'K' => {
            let py = out.y0 + out.line * OUT_LINE_H;
            if py >= 16 && py < 1080 && out.cx >= 0 && out.cx < 1920 {
                let bg = if out.invert { out.fg } else { out.bg };
                unsafe {
                    drawRect(out.cx as u32, (py - 15) as u32, (1920 - out.cx) as u32, OUT_LINE_H as u32, bg.0, bg.1, bg.2, 255);
                }
            }
        }
        b'H' | b'f' => {
            let row = if cnt >= 1 && nums[0] > 0 { nums[0] } else { 1 };
            let col = if cnt >= 2 && nums[1] > 0 { nums[1] } else { 1 };
            let cw = unsafe { measure_text(b"M\0".as_ptr()) as i32 }.max(8);
            out.line = row - 1;
            out.cx = out.x0 + (col - 1) * cw;
        }
        b'm' => {
            if cnt == 0 {
                out.fg = (255, 255, 255);
                out.bg = (0, 0, 0);
                out.invert = false;
                return;
            }
            for k in 0..cnt {
                let p = nums[k];
                match p {
                    0 => { out.fg = (255, 255, 255); out.bg = (0, 0, 0); out.invert = false; }
                    7 => out.invert = true,
                    27 => out.invert = false,
                    30..=37 => out.fg = ansi_color((p - 30) as u8, false),
                    39 => out.fg = (255, 255, 255),
                    40..=47 => out.bg = ansi_color((p - 40) as u8, false),
                    49 => out.bg = (0, 0, 0),
                    90..=97 => out.fg = ansi_color((p - 90) as u8, true),
                    _ => {}
                }
            }
        }
        _ => {}
    }
}

#[no_mangle]
pub extern "C" fn sys_out_begin(x: i32, y: i32) {
    let mut out = OUT_LOCK.lock();
    out.x0 = x;
    out.y0 = if y < 24 { 24 } else { y };
    out.cx = x;
    out.line = 0;
    out.fg = (255, 255, 255);
    out.bg = (0, 0, 0);
    out.invert = false;
    out.esc_state = 0;
    out.esc_len = 0;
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
        let mut cap = CAPTURE_LOCK.lock();
        if cap.enabled {
            let space = cap.buf.len().saturating_sub(cap.len);
            let take = bytes.len().min(space);
            let start = cap.len;
            cap.buf[start..start + take].copy_from_slice(&bytes[..take]);
            cap.len += take;
            return n as i64;
        }
    }
    {
        let mut out = OUT_LOCK.lock();
        let mut seg = [0u8; 96];
        let mut k = 0usize;

        for &b in bytes {
            if out.esc_state == 1 {
                if b == b'[' {
                    out.esc_state = 2;
                    out.esc_len = 0;
                } else {
                    out.esc_state = 0;
                }
                continue;
            } else if out.esc_state == 2 {
                if b >= 0x40 && b <= 0x7E {
                    out_handle_csi(&mut out, b);
                    out.esc_state = 0;
                    out.esc_len = 0;
                } else if out.esc_len < out.esc_buf.len() {
                    let idx = out.esc_len;
                    out.esc_buf[idx] = b;
                    out.esc_len += 1;
                }
                continue;
            }

            if b == 0x1B {
                out_flush(&mut out, &mut seg, &mut k);
                out.esc_state = 1;
            } else if b == b'\r' {
                out_flush(&mut out, &mut seg, &mut k);
                out.cx = out.x0;
            } else if b == b'\n' {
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
        out.fg = (255, 255, 255);
        out.bg = (0, 0, 0);
        out.invert = false;
        out.esc_state = 0;
        out.esc_len = 0;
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
            if a2 == 4 {
                if a1 == 0 || unsafe { user_ptr_ok(a1, 24) == 0 } {
                    return -1;
                }
                return unsafe { mouse_pop_event(a1 as *mut c_void) as i64 };
            }
            if a2 == 3 {
                #[repr(C, packed)]
                #[derive(Copy, Clone)]
                struct PxMouseEx {
                    x: u32,
                    y: u32,
                    buttons: u32,
                    wheel: i32,
                    left_clicks: u32,
                }
                if a1 == 0 || unsafe { user_ptr_ok(a1, size_of::<PxMouseEx>() as u64) == 0 } {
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
                    if !write_to_user(a1, &m) {
                        return -1;
                    }
                    return m.buttons as i64;
                }
            }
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
        num::SYS_SCREEN_INFO => {
            #[repr(C)]
            #[derive(Copy, Clone)]
            struct PxScreenInfo {
                width: u32,
                height: u32,
                pitch: u32,
                bpp: u32,
            }
            let (sw, sh) = unsafe { (g_screen_w, g_screen_h) };
            let info = PxScreenInfo {
                width: sw,
                height: sh,
                pitch: sw * 4,
                bpp: 32,
            };
            if !write_to_user(a1, &info) {
                return -1;
            }
            0
        }
        num::SYS_SLEEP_MS => {
            let ticks = (a1 + 9) / 10;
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
            let tid = unsafe { px_spawn(b"/apps/core/mkfs.ext4\0".as_ptr()) };
            if tid >= 0 {
                unsafe { px_wait(tid) as i64 }
            } else {
                let tid2 = unsafe { px_spawn(b"/drivers/mkfs_ext4\0".as_ptr()) };
                if tid2 >= 0 {
                    unsafe { px_wait(tid2) as i64 }
                } else {
                    -2
                }
            }
        }
        num::SYS_SPAWN_ASYNC => {
            let mut path_buf = [0u8; 300];
            if copy_user_cstr(a1, &mut path_buf).is_none() {
                return -1;
            }
            if a2 != 0 {
                let mut args_buf = [0u8; 512];
                if copy_user_cstr(a2, &mut args_buf).is_none() {
                    return -1;
                }
                unsafe { px_spawn_async(path_buf.as_ptr(), args_buf.as_ptr()) as i64 }
            } else {
                unsafe { px_spawn_async(path_buf.as_ptr(), core::ptr::null()) as i64 }
            }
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
            let max_items = a2.min(MAX_TASKS);
            let Some(bytes) = max_items.checked_mul(TASK_INFO_SIZE) else {
                return -1;
            };
            if bytes > 0 && (a1 == 0 || unsafe { user_ptr_ok(a1, bytes) == 0 }) {
                return -1;
            }
            unsafe { sched_snapshot_tasks(a1 as *mut c_void, max_items as i32) as i64 }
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
            let fb_bytes = (g_screen_w as u64) * (g_screen_h as u64) * 4;
            if vm_map_user(virtual_framebuffer, fb_bytes, 0) != 0 {
                return 0;
            }
            virtual_framebuffer as u64 as i64
        },
        num::SYS_FB_FLUSH => {
            unsafe { swapBuffers(0) };
            0
        }
        num::SYS_SHM_ALLOC => {
            if a1 == 0 || a1 > SHM_MAX_SIZE as u64 {
                return -1;
            }
            let sz = ((a1 as usize) + 4095) & !4095;
            let raw = unsafe { malloc(sz + 4096) };
            if raw.is_null() {
                return -1;
            }
            let aligned = ((raw as usize) + 4095) & !4095;
            unsafe { core::ptr::write_bytes(aligned as *mut u8, 0, sz) };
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
        num::SYS_SHM_MAP => {
            if a1 >= SHM_SLOTS as u64 {
                return 0;
            }
            let shm = SHM_LOCK.lock();
            let idx = a1 as usize;
            if !shm.slots[idx].used {
                return 0;
            }
            let ptr = shm.slots[idx].aligned_ptr as *mut u8;
            let sz = shm.slots[idx].size as u64;
            if unsafe { vm_map_user(ptr, sz, 0) } != 0 {
                return 0;
            }
            ptr as u64 as i64
        }
        num::SYS_FB_FLUSH_RECT => {
            let x = (a1 >> 32) as u32;
            let y = (a1 & 0xFFFF_FFFF) as u32;
            let w = (a2 >> 32) as u32;
            let h = (a2 & 0xFFFF_FFFF) as u32;
            unsafe { swapBuffersRect(x, y, w, h) };
            0
        }
        num::SYS_OUT_BEGIN => {
            sys_out_begin(a1 as i32, a2 as i32);
            0
        }
        num::SYS_OUT_CAPTURE => {
            if a1 == 0 {
                {
                    let mut cap = CAPTURE_LOCK.lock();
                    cap.enabled = false;
                    cap.len = 0;
                }
                let mut tty = TTY_IN_LOCK.lock();
                tty.head = 0;
                tty.tail = 0;
                0
            } else if a1 == 1 {
                {
                    let mut cap = CAPTURE_LOCK.lock();
                    cap.enabled = true;
                    cap.len = 0;
                }
                let mut tty = TTY_IN_LOCK.lock();
                tty.head = 0;
                tty.tail = 0;
                0
            } else if a1 == 2 {
                let Some(out) = user_bytes_slice_mut(a2, a3) else {
                    return -1;
                };
                let mut cap = CAPTURE_LOCK.lock();
                let take = cap.len.min(out.len());
                out[..take].copy_from_slice(&cap.buf[..take]);
                if take < cap.len {
                    let rem = cap.len - take;
                    for i in 0..rem {
                        cap.buf[i] = cap.buf[take + i];
                    }
                    cap.len = rem;
                } else {
                    cap.len = 0;
                }
                take as i64
            } else if a1 == 3 {
                let Some(inp) = user_bytes_slice(a2, a3) else {
                    return -1;
                };
                let mut tty = TTY_IN_LOCK.lock();
                let mut pushed = 0usize;
                let blen = tty.buf.len();
                for &b in inp {
                    let next = (tty.head + 1) % blen;
                    if next == tty.tail {
                        break;
                    }
                    let h = tty.head;
                    tty.buf[h] = b;
                    tty.head = next;
                    pushed += 1;
                }
                pushed as i64
            } else {
                -1
            }
        }
        num::SYS_IO_IN => {
            let port = a1 as u16;
            match a2 {
                1 => unsafe { inb(port) as i64 },
                2 => unsafe { inw(port) as i64 },
                4 => unsafe { inl(port) as i64 },
                _ => -22,
            }
        }
        num::SYS_IO_OUT => {
            let port = a1 as u16;
            match a2 {
                1 => unsafe { outb(port, a3 as u8) },
                2 => unsafe { outw(port, a3 as u16) },
                4 => unsafe { outl(port, a3 as u32) },
                _ => return -22,
            }
            0
        }
        num::SYS_IO_REP_INSW => {
            let port = a1 as u16;
            let words = a3 as usize;
            let bytes = match words.checked_mul(2) {
                Some(b) => b as u64,
                None => return -22,
            };
            if bytes > 0 && (a2 == 0 || unsafe { user_ptr_ok(a2, bytes) == 0 }) {
                return -14;
            }
            if words > 0 {
                unsafe { insw(port, a2 as *mut c_void, words) };
            }
            0
        }
        num::SYS_IO_REP_OUTSW => {
            let port = a1 as u16;
            let words = a3 as usize;
            let bytes = match words.checked_mul(2) {
                Some(b) => b as u64,
                None => return -22,
            };
            if bytes > 0 && (a2 == 0 || unsafe { user_ptr_ok(a2, bytes) == 0 }) {
                return -14;
            }
            if words > 0 {
                unsafe { outsw(port, a2 as *const c_void, words) };
            }
            0
        }
        num::SYS_MAP_MMIO => {
            if a1 == 0 || a2 == 0 || a2 > 64 * 1024 * 1024 {
                return 0;
            }
            if unsafe { vm_map_mmio_user(a1, a2) } != 0 {
                return 0;
            }
            a1 as i64
        }
        num::SYS_DMA_ALLOC => {
            if a1 == 0 || a1 > 16 * 1024 * 1024 {
                return 0;
            }
            let sz = ((a1 as usize) + 4095) & !4095;
            let raw = unsafe { malloc(sz + 4096) };
            if raw.is_null() {
                return 0;
            }
            let aligned = ((raw as usize) + 4095) & !4095;
            unsafe { core::ptr::write_bytes(aligned as *mut u8, 0, sz) };
            if unsafe { vm_map_user(aligned as *mut u8, sz as u64, 0) } != 0 {
                unsafe { free(raw) };
                return 0;
            }
            let tgid = unsafe { sched_current_tgid() };
            unsafe { virtio_dma_register(tgid, aligned as u64, sz as u64) };
            aligned as u64 as i64
        }
        num::SYS_VIRT_TO_PHYS => {
            if a1 == 0 {
                return 0;
            }
            unsafe { vm_virt_to_phys(a1) as i64 }
        }
        num::SYS_BLK_FALLBACK => {
            if a3 == 0 || unsafe { user_ptr_ok(a3, 512) == 0 } {
                return -14;
            }
            let ok = if a1 == 0 {
                unsafe { ahci_read_sector(a2, a3 as *mut u8) }
            } else {
                unsafe { ahci_write_sector(a2, a3 as *const u8) }
            };
            if ok { 0 } else { -5 }
        }
        num::SYS_VIO_ENUM => {
            if a2 == 0 || unsafe { user_ptr_ok(a2, 32) == 0 } {
                return -14;
            }
            unsafe { virtio_hybrid_enum(a1 as u32, a2 as *mut c_void) as i64 }
        }
        num::SYS_VIO_OPEN => {
            let tgid = unsafe { sched_current_tgid() };
            unsafe { virtio_hybrid_open(a1 as u32, a2 as u32, a3 as u32, tgid) as i64 }
        }
        num::SYS_VIO_SETUP_QUEUE => {
            if a3 == 0 || unsafe { user_ptr_ok(a3, 32) == 0 } {
                return -14;
            }
            let tgid = unsafe { sched_current_tgid() };
            unsafe { virtio_hybrid_setup_queue(a1 as u32, a2 as u16, a3 as *mut c_void, tgid) as i64 }
        }
        num::SYS_VIO_READY => {
            let tgid = unsafe { sched_current_tgid() };
            unsafe { virtio_hybrid_ready(a1 as u32, a2 as u32, tgid) as i64 }
        }
        num::SYS_VIO_KICK => {
            let tgid = unsafe { sched_current_tgid() };
            unsafe { virtio_hybrid_kick(a1 as u32, a2 as u16, a3 as u32, tgid) as i64 }
        }
        num::SYS_VIO_DEV_CFG => {
            #[repr(C)]
            #[derive(Copy, Clone)]
            struct VirtioCfgReq {
                offset: u32,
                len: u32,
                buf_va: u64,
            }
            let Some(req) = copy_from_user::<VirtioCfgReq>(a2) else {
                return -14;
            };
            if req.len == 0 || req.len > 256 || req.buf_va == 0 || unsafe { user_ptr_ok(req.buf_va, req.len as u64) == 0 } {
                return -14;
            }
            unsafe { virtio_hybrid_read_cfg(a1 as u32, req.offset, req.len, req.buf_va as *mut c_void) as i64 }
        }
        num::SYS_SVC_REGISTER => {
            let mut nbuf = [0u8; svc::SVC_NAME_LEN];
            let Some(name) = copy_user_cstr(a1, &mut nbuf) else {
                return -14;
            };
            svc::svc_register(name, a2 as i32)
        }
        num::SYS_SVC_CALL => {
            let mut nbuf = [0u8; svc::SVC_NAME_LEN];
            let Some(name) = copy_user_cstr(a1, &mut nbuf) else {
                return -14;
            };
            let Some(mut msg) = copy_from_user::<SvcMsg>(a2) else {
                return -14;
            };
            let in_slice = if msg.data_len > 0 {
                let Some(s) = user_bytes_slice(msg.data_ptr, msg.data_len as u64) else {
                    return -14;
                };
                s
            } else {
                &[]
            };
            let out_slice = if msg.out_cap > 0 {
                let Some(s) = user_bytes_slice_mut(msg.out_ptr, msg.out_cap as u64) else {
                    return -14;
                };
                s
            } else {
                &mut []
            };
            match svc::svc_call_kernel(name, msg.op, [msg.arg0, msg.arg1, msg.arg2, msg.arg3], in_slice, out_slice) {
                Ok((ret, olen)) => {
                    msg.out_len = olen as u32;
                    let _ = write_to_user(a2, &msg);
                    ret
                }
                Err(e) => e,
            }
        }
        num::SYS_SVC_RECV => {
            let mut req = unsafe { core::mem::zeroed::<SvcReq>() };
            let r = svc::svc_recv(a1 as usize, &mut req);
            if r == 0 && !write_to_user(a2, &req) {
                return -14;
            }
            r
        }
        num::SYS_SVC_REPLY => {
            let Some(rep) = copy_from_user::<SvcReply>(a3) else {
                return -14;
            };
            svc::svc_reply(a1 as usize, a2 as usize, rep.ret_val, rep.out_len)
        }
        num::SYS_SVC_EXISTS => {
            let mut nbuf = [0u8; svc::SVC_NAME_LEN];
            let Some(name) = copy_user_cstr(a1, &mut nbuf) else {
                return 0;
            };
            i64::from(svc::svc_exists(name))
        }
        _ => -1,
    }
}
