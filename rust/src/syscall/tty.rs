use crate::ffi::{drawRect, fillScreen, measure_text, printf, swapBuffers};
use crate::sync::IrqSpinlock;

use super::uaccess::{copy_bytes_to_user, copy_user_bytes_in, user_range_writable, KernelBuf, USER_BOUNCE_STACK_LEN};

const OUT_LINE_H: i32 = 20;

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
        (0, true) => (120, 130, 145),
        (1, true) => (255, 95, 105),
        (2, true) => (80, 250, 123),
        (3, true) => (255, 220, 100),
        (4, true) => (100, 190, 255),
        (5, true) => (220, 145, 255),
        (6, true) => (115, 235, 245),
        _ => (255, 255, 255),
    }
}

fn out_flush(out: &mut OutState, seg: &mut [u8; 96], k: &mut usize) {
    if *k == 0 {
        return;
    }
    seg[*k] = 0;
    let (fg, bg) = if out.invert {
        (out.bg, out.fg)
    } else {
        (out.fg, out.bg)
    };
    let py = out.y0 + out.line * OUT_LINE_H;
    if (16..1080).contains(&py) {
        unsafe {
            let w = measure_text(seg.as_ptr()) as i32;
            if w > 0 && (0..1920).contains(&out.cx) {
                drawRect(
                    out.cx as u32,
                    (py - 15) as u32,
                    w as u32,
                    OUT_LINE_H as u32,
                    bg.0,
                    bg.1,
                    bg.2,
                    255,
                );
            }
            printf(seg.as_ptr(), out.cx, py, fg.0, fg.1, fg.2, 255);
            out.cx += w;
        }
    }
    *k = 0;
}

fn out_handle_csi(out: &mut OutState, cmd: u8) {
    if out.esc_len > 0 && out.esc_buf[0] == b'?' {
        return;
    }

    let mut nums = [0i32; 8];
    let mut cnt = 0usize;
    let mut cur = 0i32;
    let mut has_num = false;

    for i in 0..out.esc_len {
        let ch = out.esc_buf[i];
        if ch.is_ascii_digit() {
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
    }
    if (has_num || cnt > 0) && cnt < nums.len() {
        nums[cnt] = if has_num { cur } else { 0 };
        cnt += 1;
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
            if (16..1080).contains(&py) && (0..1920).contains(&out.cx) {
                let bg = if out.invert { out.fg } else { out.bg };
                unsafe {
                    drawRect(
                        out.cx as u32,
                        (py - 15) as u32,
                        (1920 - out.cx) as u32,
                        OUT_LINE_H as u32,
                        bg.0,
                        bg.1,
                        bg.2,
                        255,
                    );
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
            for &p in &nums[..cnt] {
                match p {
                    0 => {
                        out.fg = (255, 255, 255);
                        out.bg = (0, 0, 0);
                        out.invert = false;
                    }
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

#[unsafe(no_mangle)]
pub extern "C" fn sys_out_begin(x: i32, y: i32) {
    let mut out = OUT_LOCK.lock();
    out.x0 = x;
    out.y0 = y.max(24);
    out.cx = x;
    out.line = 0;
    out.fg = (255, 255, 255);
    out.bg = (0, 0, 0);
    out.invert = false;
    out.esc_state = 0;
    out.esc_len = 0;
}

#[unsafe(no_mangle)]
pub extern "C" fn sys_out_lines() -> i32 {
    let out = OUT_LOCK.lock();
    out.line + i32::from(out.cx > out.x0)
}

pub(crate) fn sys_write(s_ptr: u64, n: u64) -> i64 {
    copy_user_bytes_in(s_ptr, n, sys_write_inner).unwrap_or(-1)
}

pub(crate) fn sys_write_inner(bytes: &[u8]) -> i64 {
    {
        let mut cap = CAPTURE_LOCK.lock();
        if cap.enabled {
            let space = cap.buf.len().saturating_sub(cap.len);
            let take = bytes.len().min(space);
            let start = cap.len;
            cap.buf[start..start + take].copy_from_slice(&bytes[..take]);
            cap.len += take;
            return bytes.len() as i64;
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
            }
            if out.esc_state == 2 {
                if (0x40..=0x7E).contains(&b) {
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

            match b {
                0x1B => {
                    out_flush(&mut out, &mut seg, &mut k);
                    out.esc_state = 1;
                }
                b'\r' => {
                    out_flush(&mut out, &mut seg, &mut k);
                    out.cx = out.x0;
                }
                b'\n' => {
                    out_flush(&mut out, &mut seg, &mut k);
                    out.cx = out.x0;
                    out.line += 1;
                }
                32..=255 => {
                    seg[k] = b;
                    k += 1;
                    if k == seg.len() - 1 {
                        out_flush(&mut out, &mut seg, &mut k);
                    }
                }
                _ => {}
            }
        }
        out_flush(&mut out, &mut seg, &mut k);
    }
    unsafe { swapBuffers(0) };
    bytes.len() as i64
}

pub(crate) fn sys_clear() -> i64 {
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

pub(crate) fn handle_out_capture(op: u64, buf_ptr: u64, buf_len: u64) -> i64 {
    match op {
        0 | 1 => {
            {
                let mut cap = CAPTURE_LOCK.lock();
                cap.enabled = op == 1;
                cap.len = 0;
            }
            let mut tty = TTY_IN_LOCK.lock();
            tty.head = 0;
            tty.tail = 0;
            0
        }
        2 => {
            if buf_len == 0 {
                return 0;
            }
            if !user_range_writable(buf_ptr, buf_len) {
                return -1;
            }
            let Ok(req_len) = usize::try_from(buf_len) else {
                return -1;
            };
            let max_take = req_len.min(32768);
            if max_take <= USER_BOUNCE_STACK_LEN {
                let mut sbuf = [0u8; USER_BOUNCE_STACK_LEN];
                let take = {
                    let mut cap = CAPTURE_LOCK.lock();
                    let take = cap.len.min(max_take);
                    sbuf[..take].copy_from_slice(&cap.buf[..take]);
                    let cap_len = cap.len;
                    if take < cap_len {
                        let rem = cap_len - take;
                        cap.buf.copy_within(take..cap_len, 0);
                        cap.len = rem;
                    } else {
                        cap.len = 0;
                    }
                    take
                };
                if take > 0 && !copy_bytes_to_user(buf_ptr, &sbuf[..take]) {
                    return -1;
                }
                take as i64
            } else {
                let Some(mut kbuf) = KernelBuf::new_zeroed(max_take) else {
                    return -1;
                };
                let take = {
                    let mut cap = CAPTURE_LOCK.lock();
                    let take = cap.len.min(max_take);
                    kbuf.as_mut_slice()[..take].copy_from_slice(&cap.buf[..take]);
                    let cap_len = cap.len;
                    if take < cap_len {
                        let rem = cap_len - take;
                        cap.buf.copy_within(take..cap_len, 0);
                        cap.len = rem;
                    } else {
                        cap.len = 0;
                    }
                    take
                };
                if take > 0 && !copy_bytes_to_user(buf_ptr, &kbuf.as_slice()[..take]) {
                    return -1;
                }
                take as i64
            }
        }
        3 => copy_user_bytes_in(buf_ptr, buf_len, |inp| {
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
        }).unwrap_or(-1),
        _ => -1,
    }
}
