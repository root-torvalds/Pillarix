use core::mem::size_of;

use super::io::{read_block, write_block};
use super::types::{
    read_unaligned_from_slice, write_unaligned_to_slice, Ext4Extent, Ext4ExtentHeader, Ext4Inode,
};
use super::{
    EXT4_BLOCK_SIZE, EXT4_EXTENTS_FL, EXT4_EXT_MAGIC, EXT4_INODES_PER_BLOCK, EXT4_INODE_COUNT,
    EXT4_INODE_SIZE, EXT4_INODE_TABLE_BLOCK,
};

#[inline]
fn inode_block(ino: u32) -> u32 {
    EXT4_INODE_TABLE_BLOCK + (ino - 1) / EXT4_INODES_PER_BLOCK
}

#[inline]
fn inode_offset(ino: u32) -> usize {
    (((ino - 1) % EXT4_INODES_PER_BLOCK) as usize) * EXT4_INODE_SIZE
}

pub fn read_inode(ino: u32) -> Option<Ext4Inode> {
    if ino == 0 || ino > EXT4_INODE_COUNT {
        return None;
    }
    let mut block = [0u8; EXT4_BLOCK_SIZE];
    if !read_block(inode_block(ino), &mut block) {
        return None;
    }
    let off = inode_offset(ino);
    read_unaligned_from_slice::<Ext4Inode>(&block[off..])
}

pub fn write_inode(ino: u32, inode: &Ext4Inode) -> bool {
    if ino == 0 || ino > EXT4_INODE_COUNT {
        return false;
    }
    let mut block = [0u8; EXT4_BLOCK_SIZE];
    if !read_block(inode_block(ino), &mut block) {
        return false;
    }
    let off = inode_offset(ino);
    block[off..off + EXT4_INODE_SIZE].fill(0);
    if !write_unaligned_to_slice(&mut block[off..], inode) {
        return false;
    }
    write_block(inode_block(ino), &block)
}

/// Читает заголовок экстентов и до 4 листовых экстентов из `i_block`.
pub fn parse_extents(inode: &Ext4Inode) -> Option<(Ext4ExtentHeader, [Ext4Extent; 4], usize)> {
    let hdr = read_unaligned_from_slice::<Ext4ExtentHeader>(&inode.i_block)?;
    if hdr.eh_magic != EXT4_EXT_MAGIC || hdr.eh_entries == 0 {
        return None;
    }
    let hdr_sz = size_of::<Ext4ExtentHeader>();
    let ext_sz = size_of::<Ext4Extent>();
    let max_in_iblock = (inode.i_block.len() - hdr_sz) / ext_sz;
    let count = (hdr.eh_entries as usize).min(max_in_iblock).min(4);

    let mut exts = [Ext4Extent {
        e_ee_block: 0,
        e_ee_len: 0,
        e_ee_start_hi: 0,
        e_ee_start_lo: 0,
    }; 4];

    for (i, slot) in exts.iter_mut().take(count).enumerate() {
        let start = hdr_sz + i * ext_sz;
        *slot = read_unaligned_from_slice::<Ext4Extent>(&inode.i_block[start..])?;
    }
    Some((hdr, exts, count))
}

pub fn inode_first_block(inode: &Ext4Inode) -> Option<u32> {
    let (_, exts, count) = parse_extents(inode)?;
    if count == 0 || exts[0].e_ee_start_lo == 0 {
        None
    } else {
        Some(exts[0].e_ee_start_lo)
    }
}

pub fn set_extent(inode: &mut Ext4Inode, start: u32, len: u32) {
    let hdr = Ext4ExtentHeader {
        eh_magic: EXT4_EXT_MAGIC,
        eh_entries: if len > 0 { 1 } else { 0 },
        eh_max: 4,
        eh_depth: 0,
        eh_generation: 0,
    };
    let _ = write_unaligned_to_slice(&mut inode.i_block, &hdr);

    if len > 0 {
        let ext = Ext4Extent {
            e_ee_block: 0,
            e_ee_len: len as u16,
            e_ee_start_hi: 0,
            e_ee_start_lo: start,
        };
        let hdr_sz = size_of::<Ext4ExtentHeader>();
        let _ = write_unaligned_to_slice(&mut inode.i_block[hdr_sz..], &ext);
    }
    inode.i_flags |= EXT4_EXTENTS_FL;
}
