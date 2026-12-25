use core::ffi::c_void;

#[repr(C)]
pub struct SpinlockC {
    _opaque: [u8; 8],
}

unsafe extern "C" {
    // Диск (ahci.c)
    pub fn ahci_read_sector(lba: u64, target_buffer: *mut u8) -> bool;
    pub fn ahci_write_sector(lba: u64, source_buffer: *const u8) -> bool;

    // Дисплей и графика (screen.c / print.c / qt.c / virtio_virgl.c)
    pub fn printf(s: *const u8, x: i32, y: i32, r: u8, g: u8, b: u8, a: u8);
    pub fn measure_text(s: *const u8) -> u64;
    pub fn swapBuffers(arg: i32);
    pub fn swapBuffersRect(x: u32, y: u32, w: u32, h: u32);
    pub fn fillScreen(r: u8, g: u8, b: u8, a: u8);
    pub fn drawRect(x: u32, y: u32, w: u32, h: u32, r: u8, g: u8, b: u8, a: u8);
    pub fn drawLine(x1: i32, y1: i32, x2: i32, y2: i32, r: u8, g: u8, b: u8, a: u8);
    pub fn drawEllipse(x: i32, y: i32, w: i32, h: i32, r: u8, g: u8, b: u8, a: u8);
    pub fn fillEllipse(x: i32, y: i32, w: i32, h: i32, r: u8, g: u8, b: u8, a: u8);
    pub fn drawRoundedRect(
        x: i32, y: i32, w: i32, h: i32, xr: i32, yr: i32, mode: i32, r: u8, g: u8, b: u8, a: u8,
    );
    pub fn fillRoundedRect(
        x: i32, y: i32, w: i32, h: i32, xr: i32, yr: i32, mode: i32, r: u8, g: u8, b: u8, a: u8,
    );
    pub fn drawArc(
        x: i32, y: i32, w: i32, h: i32, start: i32, span: i32, r: u8, g: u8, b: u8, a: u8,
    );
    pub fn drawPie(
        x: i32, y: i32, w: i32, h: i32, start: i32, span: i32, r: u8, g: u8, b: u8, a: u8,
    );
    pub fn drawChord(
        x: i32, y: i32, w: i32, h: i32, start: i32, span: i32, r: u8, g: u8, b: u8, a: u8,
    );

    // VirtIO GPU VirGL 2D/compositor acceleration
    pub fn virgl_is_pipeline_ready() -> i32;
    pub fn virgl_surface_upload(
        surface_id: u32,
        tex_w: u32,
        tex_h: u32,
        dx: u32,
        dy: u32,
        dw: u32,
        dh: u32,
        pixels: *const u32,
        stride_px: u32,
    ) -> i32;
    pub fn virgl_surface_blit(
        surface_id: u32,
        sx: i32,
        sy: i32,
        sw: i32,
        sh: i32,
        dx: i32,
        dy: i32,
        dw: i32,
        dh: i32,
    ) -> i32;
    pub fn virgl_surface_destroy(surface_id: u32) -> i32;
    pub fn virgl_present(x: u32, y: u32, w: u32, h: u32) -> i32;
    pub fn virgl_consume_gpu_dirty() -> i32;

    // Память, планировщик, процессы, питание
    pub fn malloc(size: usize) -> *mut u8;
    pub fn free(ptr: *mut u8);
    pub fn realloc(ptr: *mut u8, size: usize) -> *mut u8;
    pub fn user_ptr_ok(ptr: u64, size: u64) -> i32;
    pub fn user_ptr_ok_write(ptr: u64, size: u64) -> i32;
    pub fn copy_from_user_safe(kdst: *mut c_void, uptr: u64, len: u64) -> i32;
    pub fn copy_to_user_safe(uptr: u64, ksrc: *const c_void, len: u64) -> i32;
    pub fn futex_wake_op_atomic_user(uaddr: u64, fop: u32, oparg: u32, out_old: *mut u32) -> i32;
    pub fn vm_map_user(addr: *mut u8, size: u64, flags: i32) -> i32;
    pub fn vm_map_va_to_pa_user(va_start: u64, pa_start: u64, len: u64, exec: i32) -> i32;
    pub fn vm_protect_user(addr: u64, len: u64, prot: u64) -> i32;
    pub fn vm_unmap_range(addr: u64, len: u64) -> i32;
    // Порты ввода-вывода, MMIO, DMA, транспорт VirtIO
    pub fn inb(port: u16) -> u8;
    pub fn outb(port: u16, val: u8);
    pub fn inw(port: u16) -> u16;
    pub fn outw(port: u16, val: u16);
    pub fn inl(port: u16) -> u32;
    pub fn outl(port: u16, val: u32);
    pub fn insw(port: u16, addr: *mut c_void, count: usize);
    pub fn outsw(port: u16, addr: *const c_void, count: usize);
    pub fn vm_map_mmio_user(phys_addr: u64, len: u64) -> i32;
    pub fn vm_virt_to_phys(va: u64) -> u64;
    pub fn virtio_dma_register(tgid: i32, phys_addr: u64, len: u64);
    pub fn virtio_hybrid_enum(index: u32, out_info: *mut c_void) -> i32;
    pub fn virtio_hybrid_open(dev_id: u32, feat_low: u32, feat_high: u32, tgid: i32) -> i32;
    pub fn virtio_hybrid_setup_queue(dev_id: u32, queue_idx: u16, out_q: *mut c_void, tgid: i32) -> i32;
    pub fn virtio_hybrid_ready(dev_id: u32, ok: u32, tgid: i32) -> i32;
    pub fn virtio_hybrid_kick(dev_id: u32, queue_idx: u16, flags: u32, tgid: i32) -> i32;
    pub fn virtio_hybrid_read_cfg(dev_id: u32, offset: u32, len: u32, out_buf: *mut c_void) -> i32;

    pub fn kbd_wait_char() -> i32;
    pub fn sched_yield();
    pub fn sched_exit_current(code: u64);
    pub fn sched_exit_group(code: u64);
    pub fn sched_clone_user_thread(child_rsp: u64, tls_base: u64, has_tls: i32) -> i32;
    pub fn sched_fork_user_process() -> i32;
    pub fn sched_current_tid() -> i32;
    pub fn sched_current_tgid() -> i32;
    pub fn sched_set_current_fs_base(base: u64);
    pub fn sched_get_current_fs_base() -> u64;
    pub fn sched_current_user_bounds(base_out: *mut u64, size_out: *mut u64) -> i32;
    pub fn sched_current_heap_bounds(start_out: *mut u64, end_out: *mut u64) -> i32;
    pub fn sched_current_exe_path(out: *mut u8, max_len: i32) -> i32;
    pub fn sched_prepare_block_current();
    pub fn sched_block_current();
    pub fn sched_block_current_until(wake_tick: u64);
    pub fn sched_wake_task(tid: i32) -> i32;
    pub fn sched_set_task_prio(tid: i32, prio: i32) -> i32;
    pub fn sched_get_total_ticks() -> u64;
    pub fn sched_snapshot_tasks_user(user_out: u64, max_items: i32) -> i32;
    pub fn sched_get_cpu_task_count(cpu: i32) -> i32;
    pub fn sched_get_cpu_ticks(cpu: i32) -> u64;
    pub fn smp_cpu_count() -> i32;
    pub fn px_spawn(path: *const u8) -> i32;
    pub fn px_spawn_args(path: *const u8, args: *const u8) -> i32;
    pub fn px_spawn_async(path: *const u8, args: *const u8) -> i32;
    pub fn px_spawn_async_as(path: *const u8, args: *const u8, uid: u32, gid: u32) -> i32;
    pub fn mouse_pop_event(out_ev: *mut c_void) -> i32;
    pub fn input_wait(timeout_ms: u64) -> i32;
    pub fn px_wait(tid: i32) -> u64;
    pub fn sys_reset();
    pub fn sys_shutdown();

    // Спинлок для глобальных переменных C (kbd_lock)
    pub fn rs_spin_lock_irqsave(lock: *mut SpinlockC) -> u64;
    pub fn rs_spin_unlock_irqrestore(lock: *mut SpinlockC, flags: u64);

    // Глобальные переменные ядра C
    pub static mut mouse_x: i32;
    pub static mut mouse_y: i32;
    pub static mut mouse_buttons: i32;
    pub static mut mouse_click_event: i32;
    pub static mut mouse_wheel: i32;
    pub static mut mouse_left_clicks: i32;
    pub static mut virtual_framebuffer: *mut u8;
    pub static g_screen_w: u32;
    pub static g_screen_h: u32;
    pub static kbd_ring_buffer: [u8; 256];
    pub static mut kbd_head: i32;
    pub static mut kbd_tail: i32;
    pub static mut kbd_lock: SpinlockC;
}

pub fn kprint_str(s: &str, x: i32, y: i32, r: u8, g: u8, b: u8, a: u8) {
    let mut buf = [0u8; 260];
    let bytes = s.as_bytes();
    let len = bytes.len().min(buf.len() - 1);
    buf[..len].copy_from_slice(&bytes[..len]);
    buf[len] = 0;
    unsafe {
        printf(buf.as_ptr(), x, y, r, g, b, a);
    }
}
