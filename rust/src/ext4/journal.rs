use super::io::write_block;
use super::{EXT4_BLOCK_SIZE, EXT4_JOURNAL_BLOCK, EXT4_JOURNAL_BLOCKS};

const JBD2_MAGIC: u32 = 0xC03B_3998;
const JBD2_SUPERBLOCK_V2: u32 = 4;

pub fn journal_format() {
    let mut sb = [0u8; EXT4_BLOCK_SIZE];
    sb[0x00..0x04].copy_from_slice(&JBD2_MAGIC.to_be_bytes());
    sb[0x04..0x08].copy_from_slice(&JBD2_SUPERBLOCK_V2.to_be_bytes());
    sb[0x08..0x0C].copy_from_slice(&1u32.to_be_bytes());
    sb[0x0C..0x10].copy_from_slice(&(EXT4_BLOCK_SIZE as u32).to_be_bytes());
    sb[0x10..0x14].copy_from_slice(&EXT4_JOURNAL_BLOCKS.to_be_bytes());
    sb[0x14..0x18].copy_from_slice(&1u32.to_be_bytes());
    sb[0x18..0x1C].copy_from_slice(&1u32.to_be_bytes());
    sb[0x1C..0x20].copy_from_slice(&0u32.to_be_bytes());
    for i in 0..16 {
        sb[0x30 + i] = (i + 1) as u8;
    }
    sb[0x40..0x44].copy_from_slice(&1u32.to_be_bytes());
    let _ = write_block(EXT4_JOURNAL_BLOCK, &sb);
}
