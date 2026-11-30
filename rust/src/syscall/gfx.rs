use crate::ffi::{
    drawArc, drawChord, drawEllipse, drawLine, drawPie, drawRect, drawRoundedRect, fillEllipse,
    fillRoundedRect, g_screen_h, g_screen_w, measure_text, printf, swapBuffers, swapBuffersRect,
    virtual_framebuffer, vm_map_user,
};

use super::uaccess::{copy_from_user, copy_user_cstr_truncate, write_to_user};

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

#[repr(C)]
#[derive(Copy, Clone)]
struct PxScreenInfo {
    width: u32,
    height: u32,
    pitch: u32,
    bpp: u32,
}

pub(crate) fn draw_rect(arg: u64) -> i64 {
    let Some(p) = copy_from_user::<PxGfxArgs>(arg) else { return -1 };
    unsafe { drawRect(p.a, p.b, p.c, p.d, p.r, p.g, p.bl, p.al) };
    0
}

pub(crate) fn draw_line(arg: u64) -> i64 {
    let Some(p) = copy_from_user::<PxGfxArgs>(arg) else { return -1 };
    unsafe { drawLine(p.a as i32, p.b as i32, p.c as i32, p.d as i32, p.r, p.g, p.bl, p.al) };
    0
}

pub(crate) fn draw_ellipse(arg: u64, filled: bool) -> i64 {
    let Some(p) = copy_from_user::<PxGfxArgs>(arg) else { return -1 };
    unsafe {
        if filled {
            fillEllipse(p.a as i32, p.b as i32, p.c as i32, p.d as i32, p.r, p.g, p.bl, p.al);
        } else {
            drawEllipse(p.a as i32, p.b as i32, p.c as i32, p.d as i32, p.r, p.g, p.bl, p.al);
        }
    }
    0
}

pub(crate) fn draw_round_rect(arg: u64, filled: bool) -> i64 {
    let Some(p) = copy_from_user::<PxRoundRectArgs>(arg) else { return -1 };
    unsafe {
        if filled {
            fillRoundedRect(
                p.x as i32, p.y as i32, p.w as i32, p.h as i32,
                p.x_radius as i32, p.y_radius as i32, p.mode as i32,
                p.r, p.g, p.b, p.a,
            );
        } else {
            drawRoundedRect(
                p.x as i32, p.y as i32, p.w as i32, p.h as i32,
                p.x_radius as i32, p.y_radius as i32, p.mode as i32,
                p.r, p.g, p.b, p.a,
            );
        }
    }
    0
}

pub(crate) enum ArcKind {
    Arc,
    Pie,
    Chord,
}

pub(crate) fn draw_arc_kind(arg: u64, kind: ArcKind) -> i64 {
    let Some(p) = copy_from_user::<PxArcArgs>(arg) else { return -1 };
    unsafe {
        match kind {
            ArcKind::Arc => drawArc(
                p.x as i32, p.y as i32, p.w as i32, p.h as i32,
                p.start_angle, p.span_angle, p.r, p.g, p.b, p.a,
            ),
            ArcKind::Pie => drawPie(
                p.x as i32, p.y as i32, p.w as i32, p.h as i32,
                p.start_angle, p.span_angle, p.r, p.g, p.b, p.a,
            ),
            ArcKind::Chord => drawChord(
                p.x as i32, p.y as i32, p.w as i32, p.h as i32,
                p.start_angle, p.span_angle, p.r, p.g, p.b, p.a,
            ),
        }
    }
    0
}

pub(crate) fn draw_text(arg: u64) -> i64 {
    let Some(p) = copy_from_user::<PxTextArgs>(arg) else { return -1 };
    if p.text == 0 {
        return -1;
    }
    let mut buf = [0u8; 256];
    copy_user_cstr_truncate(p.text, &mut buf);
    unsafe { printf(buf.as_ptr(), p.x as i32, p.y as i32, p.r, p.g, p.b, p.a) };
    0
}

pub(crate) fn measure_text_user(uptr: u64) -> i64 {
    if uptr == 0 {
        return 0;
    }
    let mut buf = [0u8; 256];
    copy_user_cstr_truncate(uptr, &mut buf);
    unsafe { measure_text(buf.as_ptr()) as i64 }
}

pub(crate) fn screen_info(uptr: u64) -> i64 {
    let (sw, sh) = unsafe { (g_screen_w, g_screen_h) };
    let info = PxScreenInfo {
        width: sw,
        height: sh,
        pitch: sw * 4,
        bpp: 32,
    };
    if write_to_user(uptr, &info) { 0 } else { -1 }
}

pub(crate) fn map_framebuffer() -> i64 {
    unsafe {
        if virtual_framebuffer.is_null() {
            return 0;
        }
        let fb_bytes = (g_screen_w as u64) * (g_screen_h as u64) * 4;
        if vm_map_user(virtual_framebuffer, fb_bytes, 0) != 0 {
            return 0;
        }
        virtual_framebuffer as u64 as i64
    }
}

pub(crate) fn flush_fb() -> i64 {
    unsafe { swapBuffers(0) };
    0
}

pub(crate) fn flush_fb_rect(packed_xy: u64, packed_wh: u64) -> i64 {
    let x = (packed_xy >> 32) as u32;
    let y = (packed_xy & 0xFFFF_FFFF) as u32;
    let w = (packed_wh >> 32) as u32;
    let h = (packed_wh & 0xFFFF_FFFF) as u32;
    unsafe { swapBuffersRect(x, y, w, h) };
    0
}
