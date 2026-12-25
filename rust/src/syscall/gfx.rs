use crate::ffi::{
    drawArc, drawChord, drawEllipse, drawLine, drawPie, drawRect, drawRoundedRect, fillEllipse,
    fillRoundedRect, g_screen_h, g_screen_w, measure_text, printf, swapBuffers, swapBuffersRect,
    virgl_is_pipeline_ready, virgl_present, virgl_surface_blit, virgl_surface_destroy,
    virgl_surface_upload, virtual_framebuffer, vm_map_user,
};

use super::uaccess::{
    copy_bytes_from_user, copy_from_user, copy_user_cstr_truncate, write_to_user, KernelBuf,
    USER_BOUNCE_STACK_LEN,
};

#[repr(C)]
#[derive(Copy, Clone)]
struct PxTextArgs {
    text: u64,
    x: u32,
    y: u32,
    r: u8,
    g: u8,
    b: u8,
    a: u8,
    _pad: u32,
}

#[repr(C)]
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

#[repr(C)]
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

#[repr(C)]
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

#[repr(C)]
#[derive(Copy, Clone)]
struct PxVirglUploadArgs {
    surface_id: u32,
    tex_w: u32,
    tex_h: u32,
    dx: u32,
    dy: u32,
    dw: u32,
    dh: u32,
    stride_px: u32,
    pixels: u64,
}

#[repr(C)]
#[derive(Copy, Clone)]
struct PxVirglBlitArgs {
    surface_id: u32,
    sx: i32,
    sy: i32,
    sw: i32,
    sh: i32,
    dx: i32,
    dy: i32,
    dw: i32,
    dh: i32,
}

const _: () = {
    assert!(core::mem::size_of::<PxScreenInfo>() == 16);
    assert!(core::mem::size_of::<PxGfxArgs>() == 20);
    assert!(core::mem::size_of::<PxRoundRectArgs>() == 32);
    assert!(core::mem::size_of::<PxArcArgs>() == 28);
    assert!(core::mem::size_of::<PxTextArgs>() == 24);
    assert!(core::mem::size_of::<PxVirglUploadArgs>() == 40);
    assert!(core::mem::size_of::<PxVirglBlitArgs>() == 36);
};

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

pub(crate) fn virgl_status() -> i64 {
    unsafe { virgl_is_pipeline_ready() as i64 }
}

pub(crate) fn virgl_upload(arg: u64) -> i64 {
    let Some(p) = copy_from_user::<PxVirglUploadArgs>(arg) else { return -1 };
    if p.tex_w == 0 || p.tex_h == 0 || p.pixels == 0 {
        return unsafe { virgl_surface_destroy(p.surface_id) as i64 };
    }
    if p.dw == 0 || p.dh == 0 || p.stride_px == 0 || p.dx >= p.tex_w || p.dy >= p.tex_h {
        return -1;
    }
    let eff_dh = p.dh.min(p.tex_h - p.dy);
    let last_row = (p.dy as u64).saturating_add(eff_dh as u64);
    let byte_len = last_row
        .saturating_mul(p.stride_px as u64)
        .saturating_mul(4);
    let Ok(len_usize) = usize::try_from(byte_len) else {
        return -14;
    };
    if len_usize == 0 {
        return -14;
    }
    if len_usize <= USER_BOUNCE_STACK_LEN {
        #[repr(C, align(4))]
        struct AlignedBounce([u8; USER_BOUNCE_STACK_LEN]);
        let mut sbuf = AlignedBounce([0u8; USER_BOUNCE_STACK_LEN]);
        if !copy_bytes_from_user(p.pixels, &mut sbuf.0[..len_usize]) {
            return -14;
        }
        unsafe {
            virgl_surface_upload(
                p.surface_id,
                p.tex_w,
                p.tex_h,
                p.dx,
                p.dy,
                p.dw,
                p.dh,
                sbuf.0.as_ptr() as *const u32,
                p.stride_px,
            ) as i64
        }
    } else {
        let Some(mut kbuf) = KernelBuf::new_zeroed(len_usize) else {
            return -12; // -ENOMEM
        };
        if !copy_bytes_from_user(p.pixels, kbuf.as_mut_slice()) {
            return -14;
        }
        unsafe {
            virgl_surface_upload(
                p.surface_id,
                p.tex_w,
                p.tex_h,
                p.dx,
                p.dy,
                p.dw,
                p.dh,
                kbuf.as_slice().as_ptr() as *const u32,
                p.stride_px,
            ) as i64
        }
    }
}

pub(crate) fn virgl_blit(arg: u64) -> i64 {
    let Some(p) = copy_from_user::<PxVirglBlitArgs>(arg) else { return -1 };
    unsafe {
        virgl_surface_blit(
            p.surface_id,
            p.sx,
            p.sy,
            p.sw,
            p.sh,
            p.dx,
            p.dy,
            p.dw,
            p.dh,
        ) as i64
    }
}

pub(crate) fn virgl_flush(packed_xy: u64, packed_wh: u64) -> i64 {
    let x = (packed_xy >> 32) as u32;
    let y = (packed_xy & 0xFFFF_FFFF) as u32;
    let w = (packed_wh >> 32) as u32;
    let h = (packed_wh & 0xFFFF_FFFF) as u32;
    unsafe {
        if virgl_is_pipeline_ready() == 0 {
            return -1;
        }
        virgl_present(x, y, w, h) as i64
    }
}
