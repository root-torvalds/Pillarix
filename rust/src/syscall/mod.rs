pub use crate::posix;

use crate::ffi::{kbd_wait_char, sched_get_total_ticks, sched_yield};

mod fs;
mod gfx;
mod io;
mod proc;
mod shm;
mod svc;
mod tty;
pub(crate) use tty::sys_write_inner;
pub(crate) mod uaccess;

pub(crate) use shm::{shm_acquire_handle, shm_acquire_owned, shm_cleanup_tgid, shm_release, ShmHandle};
pub(crate) use tty::{tty_capture_active, tty_in_read_byte};
pub use tty::{sys_out_begin, sys_out_lines};

pub(crate) mod errno {
    pub const EIO: i64 = -5;
    pub const EFAULT: i64 = -14;
    pub const EINVAL: i64 = -22;
}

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
    pub const SYS_SPAWN_ASYNC_AS: u64 = 62;
    pub const SYS_VIRGL_STATUS: u64 = 63;
    pub const SYS_VIRGL_UPLOAD: u64 = 64;
    pub const SYS_VIRGL_BLIT: u64 = 65;
    pub const SYS_VIRGL_FLUSH: u64 = 66;
    pub const SYS_WAIT_INPUT: u64 = 67;
    pub const SYS_SET_PRIORITY: u64 = 68;
    pub const PX_SYSCALL_COUNT: u64 = 69;
}

const _: () = {
    assert!(num::SYS_EXIT == 0);
    assert!(num::SYS_SVC_EXISTS == 61);
    assert!(num::SYS_SPAWN_ASYNC_AS == 62);
    assert!(num::SYS_VIRGL_STATUS == 63);
    assert!(num::SYS_VIRGL_UPLOAD == 64);
    assert!(num::SYS_VIRGL_BLIT == 65);
    assert!(num::SYS_VIRGL_FLUSH == 66);
    assert!(num::SYS_WAIT_INPUT == 67);
    assert!(num::SYS_SET_PRIORITY == 68);
    assert!(num::PX_SYSCALL_COUNT == num::SYS_SET_PRIORITY + 1);
};

#[unsafe(no_mangle)]
pub extern "C" fn syscall_dispatch(num_id: u64, a1: u64, a2: u64, a3: u64) -> i64 {

    match num_id {
        num::SYS_WRITE => tty::sys_write(a1, a2),
        num::SYS_GETKEY => unsafe { kbd_wait_char() as i64 },
        num::SYS_CLEAR => {
            if a1 == 1 {
                tty::sys_out_begin(a2 as i32, a3 as i32);
                0
            } else {
                tty::sys_clear()
            }
        }
        num::SYS_DRAW_RECT => gfx::draw_rect(a1),
        num::SYS_DRAW_LINE => gfx::draw_line(a1),
        num::SYS_SWAP => {
            unsafe { crate::ffi::swapBuffers(0) };
            0
        }
        num::SYS_GET_MOUSE => io::get_mouse(a1, a2),
        num::SYS_DRAW_TEXT => gfx::draw_text(a1),
        num::SYS_DRAW_ELLIPSE => gfx::draw_ellipse(a1, false),
        num::SYS_MEASURE_TEXT => gfx::measure_text_user(a1),
        num::SYS_DRAW_ROUND_RECT => gfx::draw_round_rect(a1, false),
        num::SYS_DRAW_ARC => gfx::draw_arc_kind(a1, gfx::ArcKind::Arc),
        num::SYS_DRAW_PIE => gfx::draw_arc_kind(a1, gfx::ArcKind::Pie),
        num::SYS_DRAW_CHORD => gfx::draw_arc_kind(a1, gfx::ArcKind::Chord),
        num::SYS_FILL_ELLIPSE => gfx::draw_ellipse(a1, true),
        num::SYS_FILL_ROUND_RECT => gfx::draw_round_rect(a1, true),
        num::SYS_YIELD => {
            unsafe { sched_yield() };
            0
        }
        num::SYS_GET_TICKS => unsafe { sched_get_total_ticks() as i64 },
        num::SYS_GET_SCANCODE => io::get_scancode(a1),
        num::SYS_FS_READ => fs::fs_read(a1, a2, a3),
        num::SYS_FS_WRITE => fs::fs_write(a1, a2, a3),
        num::SYS_FS_MKDIR => fs::fs_mkdir(a1),
        num::SYS_FS_IS_DIR => fs::fs_is_dir(a1),
        num::SYS_FS_LIST => fs::fs_list(a1, a2, a3),
        num::SYS_FS_MKFS => fs::fs_mkfs(),
        num::SYS_SPAWN => proc::spawn(a1, a2, false),
        num::SYS_WAIT => proc::wait(a1),
        num::SYS_PS => proc::ps(a1, a2),
        num::SYS_CORES => proc::cores(a1, a2),
        num::SYS_REBOOT => proc::reboot(),
        num::SYS_SHUTDOWN => proc::shutdown(),
        num::SYS_FS_REMOVE => fs::fs_remove(a1),
        num::SYS_MAP_FB => gfx::map_framebuffer(),
        num::SYS_FB_FLUSH => gfx::flush_fb(),
        num::SYS_SHM_ALLOC => shm::shm_alloc(a1, a2),
        num::SYS_SHM_MAP => shm::shm_map(a1),
        num::SYS_OUT_BEGIN => {
            tty::sys_out_begin(a1 as i32, a2 as i32);
            0
        }
        num::SYS_OUT_CAPTURE => tty::handle_out_capture(a1, a2, a3),
        num::SYS_FB_FLUSH_RECT => gfx::flush_fb_rect(a1, a2),
        num::SYS_SLEEP_MS => proc::sleep_ms(a1),
        num::SYS_SCREEN_INFO => gfx::screen_info(a1),
        num::SYS_SPAWN_ASYNC => proc::spawn(a1, a2, true),
        num::SYS_IO_IN => io::io_in(a1 as u16, a2),
        num::SYS_IO_OUT => io::io_out(a1 as u16, a2, a3),
        num::SYS_IO_REP_INSW => io::io_rep_sw(a1 as u16, a2, a3 as usize, true),
        num::SYS_IO_REP_OUTSW => io::io_rep_sw(a1 as u16, a2, a3 as usize, false),
        num::SYS_MAP_MMIO => io::map_mmio(a1, a2),
        num::SYS_DMA_ALLOC => io::dma_alloc(a1),
        num::SYS_VIRT_TO_PHYS => io::virt_to_phys(a1),
        num::SYS_BLK_FALLBACK => io::blk_fallback(a1 != 0, a2, a3),
        num::SYS_VIO_ENUM => io::vio_enum(a1 as u32, a2),
        num::SYS_VIO_OPEN => io::vio_open(a1 as u32, a2 as u32, a3 as u32),
        num::SYS_VIO_SETUP_QUEUE => io::vio_setup_queue(a1 as u32, a2 as u16, a3),
        num::SYS_VIO_READY => io::vio_ready(a1 as u32, a2 as u32),
        num::SYS_VIO_KICK => io::vio_kick(a1 as u32, a2 as u16, a3 as u32),
        num::SYS_VIO_DEV_CFG => io::vio_dev_cfg(a1 as u32, a2),
        num::SYS_SVC_REGISTER => svc::svc_register(a1, a2 as i32),
        num::SYS_SVC_CALL => svc::svc_call(a1, a2),
        num::SYS_SVC_RECV => svc::svc_recv(a1 as usize, a2),
        num::SYS_SVC_REPLY => svc::svc_reply(a1 as usize, a2 as usize, a3),
        num::SYS_SVC_EXISTS => svc::svc_exists(a1),
        num::SYS_SPAWN_ASYNC_AS => proc::spawn_as(a1, a2, a3),
        num::SYS_VIRGL_STATUS => gfx::virgl_status(),
        num::SYS_VIRGL_UPLOAD => gfx::virgl_upload(a1),
        num::SYS_VIRGL_BLIT => gfx::virgl_blit(a1),
        num::SYS_VIRGL_FLUSH => gfx::virgl_flush(a1, a2),
        num::SYS_WAIT_INPUT => io::wait_input(a1),
        num::SYS_SET_PRIORITY => proc::set_priority(a1 as i64, a2),
        _ => -1,
    }
}
