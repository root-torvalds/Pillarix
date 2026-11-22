use super::{EXT4_BLOCK_SIZE, EXT4_SECTORS_PER_BLOCK};
use crate::ffi::{ahci_read_sector, ahci_write_sector};

/// Читает блок ФС (1 КБ = 2 сектора по 512 байт).
pub fn read_block(block: u32, buf: &mut [u8; EXT4_BLOCK_SIZE]) -> bool {
    let lba = (block as u64) * EXT4_SECTORS_PER_BLOCK;
    unsafe {
        let first = ahci_read_sector(lba, buf.as_mut_ptr());
        let second = ahci_read_sector(lba + 1, buf[512..].as_mut_ptr());
        first && second
    }
}

/// Записывает блок ФС (1 КБ = 2 сектора по 512 байт).
pub fn write_block(block: u32, buf: &[u8; EXT4_BLOCK_SIZE]) -> bool {
    let lba = (block as u64) * EXT4_SECTORS_PER_BLOCK;
    unsafe {
        let first = ahci_write_sector(lba, buf.as_ptr());
        let second = ahci_write_sector(lba + 1, buf[512..].as_ptr());
        first && second
    }
}
