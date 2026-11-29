use super::{EXT4_BLOCK_SIZE, EXT4_SECTORS_PER_BLOCK};
use crate::ffi::{ahci_read_sector, ahci_write_sector, sched_current_tid};
use crate::svc::{svc_call_kernel, svc_owner_tid};

const BLK_OP_READ_SECTORS: u32 = 1;
const BLK_OP_WRITE_SECTORS: u32 = 2;

fn pick_userspace_blk() -> Option<&'static str> {
    let cur = unsafe { sched_current_tid() };
    for name in ["blk.virtio", "blk.ide"] {
        if let Some(owner) = svc_owner_tid(name) {
            if cur < 0 || cur != owner {
                return Some(name);
            }
        }
    }
    None
}

/// Читает блок ФС (1 КБ = 2 сектора по 512 байт).
pub fn read_block(block: u32, buf: &mut [u8; EXT4_BLOCK_SIZE]) -> bool {
    let lba = (block as u64) * EXT4_SECTORS_PER_BLOCK;
    if let Some(svc) = pick_userspace_blk() {
        if let Ok((ret, olen)) = svc_call_kernel(
            svc,
            BLK_OP_READ_SECTORS,
            [lba, EXT4_SECTORS_PER_BLOCK, 0, 0],
            &[],
            buf,
        ) {
            if ret == 0 && olen == EXT4_BLOCK_SIZE {
                return true;
            }
        }
    }
    unsafe {
        let first = ahci_read_sector(lba, buf.as_mut_ptr());
        let second = ahci_read_sector(lba + 1, buf[512..].as_mut_ptr());
        first && second
    }
}

/// Записывает блок ФС (1 КБ = 2 сектора по 512 байт).
pub fn write_block(block: u32, buf: &[u8; EXT4_BLOCK_SIZE]) -> bool {
    let lba = (block as u64) * EXT4_SECTORS_PER_BLOCK;
    if let Some(svc) = pick_userspace_blk() {
        let mut empty_out = [];
        if let Ok((ret, _)) = svc_call_kernel(
            svc,
            BLK_OP_WRITE_SECTORS,
            [lba, EXT4_SECTORS_PER_BLOCK, 0, 0],
            buf,
            &mut empty_out,
        ) {
            if ret == 0 {
                return true;
            }
        }
    }
    unsafe {
        let first = ahci_write_sector(lba, buf.as_ptr());
        let second = ahci_write_sector(lba + 1, buf[512..].as_ptr());
        first && second
    }
}
