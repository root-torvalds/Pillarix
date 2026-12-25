use super::dir::dir_format;
use super::inode::set_extent;
use super::io::write_block;
use super::journal::journal_format;
use super::types::{write_unaligned_to_slice, Ext4GroupDesc, Ext4Inode, Ext4SuperBlock};
use super::{
    EXT4_BLOCKS_TOTAL, EXT4_BLOCK_BITMAP_BLOCK, EXT4_BLOCK_SIZE, EXT4_GROUP_DESC_BLOCK,
    EXT4_INODES_PER_BLOCK, EXT4_INODE_BITMAP_BLOCK, EXT4_INODE_COUNT, EXT4_INODE_SIZE,
    EXT4_INODE_TABLE_BLOCK, EXT4_INODE_TABLE_BLOCKS, EXT4_JOURNAL_BLOCK, EXT4_JOURNAL_BLOCKS,
    EXT4_JOURNAL_INO, EXT4_MKFS_WIPE_BLOCKS, EXT4_MODE_DIR, EXT4_MODE_FILE, EXT4_ROOT_DIR_BLOCK,
    EXT4_ROOT_INO, EXT4_SUPERBLOCK_BLOCK, EXT4_SUPER_MAGIC, EXT4_USED_BLOCKS_END,
};

struct MkfsInode {
    ino: u32,
    mode: u16,
    size: u32,
    links: u16,
    block: u32,
    blocks: u32,
}

const F: u16 = EXT4_MODE_FILE;
const D: u16 = EXT4_MODE_DIR;

static MKFS_INODES: &[MkfsInode] = &[
    MkfsInode { ino: 1,  mode: F, size: 0,    links: 1,  block: 0,    blocks: 0 },
    MkfsInode { ino: 2,  mode: D, size: 1024, links: 11, block: 1125, blocks: 1 },
    MkfsInode { ino: 3,  mode: F, size: 0,    links: 1,  block: 0,    blocks: 0 },
    MkfsInode { ino: 4,  mode: F, size: 0,    links: 1,  block: 0,    blocks: 0 },
    MkfsInode { ino: 5,  mode: F, size: 0,    links: 1,  block: 0,    blocks: 0 },
    MkfsInode { ino: 6,  mode: D, size: 1024, links: 2,  block: 0,    blocks: 0 },
    MkfsInode { ino: 7,  mode: F, size: 0,    links: 1,  block: 0,    blocks: 0 },
    MkfsInode { ino: 8,  mode: F, size: 1024 * EXT4_JOURNAL_BLOCKS, links: 1, block: EXT4_JOURNAL_BLOCK, blocks: EXT4_JOURNAL_BLOCKS },
    MkfsInode { ino: 9,  mode: F, size: 0,    links: 1,  block: 0,    blocks: 0 },
    MkfsInode { ino: 10, mode: F, size: 0,    links: 1,  block: 0,    blocks: 0 },
    MkfsInode { ino: 11, mode: D, size: 1024, links: 2,  block: 1126, blocks: 1 },
    MkfsInode { ino: 12, mode: D, size: 1024, links: 4,  block: 1127, blocks: 1 },
    MkfsInode { ino: 13, mode: F, size: 512,  links: 1,  block: 1128, blocks: 1 },
    MkfsInode { ino: 14, mode: F, size: 512,  links: 1,  block: 1129, blocks: 1 },
    MkfsInode { ino: 15, mode: D, size: 1024, links: 5,  block: 1130, blocks: 1 },
    MkfsInode { ino: 16, mode: D, size: 1024, links: 2,  block: 1131, blocks: 1 },
    MkfsInode { ino: 17, mode: D, size: 1024, links: 2,  block: 1132, blocks: 1 },
    MkfsInode { ino: 18, mode: D, size: 1024, links: 2,  block: 1133, blocks: 1 },
    MkfsInode { ino: 19, mode: D, size: 1024, links: 4,  block: 1134, blocks: 1 },
    MkfsInode { ino: 20, mode: D, size: 1024, links: 2,  block: 1135, blocks: 1 },
    MkfsInode { ino: 21, mode: D, size: 1024, links: 2,  block: 1136, blocks: 1 },
    MkfsInode { ino: 22, mode: D, size: 1024, links: 4,  block: 1137, blocks: 1 },
    MkfsInode { ino: 23, mode: F, size: 64,   links: 1,  block: 1138, blocks: 1 },
    MkfsInode { ino: 24, mode: F, size: 64,   links: 1,  block: 1139, blocks: 1 },
    MkfsInode { ino: 25, mode: D, size: 1024, links: 2,  block: 1140, blocks: 1 },
    MkfsInode { ino: 26, mode: D, size: 1024, links: 3,  block: 1141, blocks: 1 },
    MkfsInode { ino: 27, mode: D, size: 1024, links: 2,  block: 1142, blocks: 1 },
    MkfsInode { ino: 28, mode: F, size: 128,  links: 1,  block: 1143, blocks: 1 },
    MkfsInode { ino: 29, mode: D, size: 1024, links: 4,  block: 1144, blocks: 1 },
    MkfsInode { ino: 30, mode: D, size: 1024, links: 2,  block: 1145, blocks: 1 },
    MkfsInode { ino: 31, mode: D, size: 1024, links: 2,  block: 1146, blocks: 1 },
    MkfsInode { ino: 32, mode: D, size: 1024, links: 4,  block: 1147, blocks: 1 },
    MkfsInode { ino: 33, mode: D, size: 1024, links: 2,  block: 1148, blocks: 1 },
    MkfsInode { ino: 34, mode: D, size: 1024, links: 2,  block: 1149, blocks: 1 },
];

fn wipe_blocks() {
    let zero = [0u8; EXT4_BLOCK_SIZE];
    for b in 0..=EXT4_MKFS_WIPE_BLOCKS {
        let _ = write_block(b, &zero);
    }
}

fn write_superblock() {
    let mut buf = [0u8; EXT4_BLOCK_SIZE];
    let mut uuid = [0u8; 16];
    for (i, b) in uuid.iter_mut().enumerate() {
        *b = (i + 1) as u8;
    }
    let mut volume_name = [0u8; 16];
    volume_name[..11].copy_from_slice(b"AnalOS_Ext4");

    let sb = Ext4SuperBlock {
        inodecount: EXT4_INODE_COUNT,
        blockcount: EXT4_BLOCKS_TOTAL,
        r_blocks_count: 200,
        free_blockcount: 6988,
        free_inodecount: 222,
        first_data_block: 1,
        log_block_size: 0,
        log_frag_size: 0,
        blockper_group: EXT4_BLOCKS_TOTAL,
        frags_per_group: EXT4_BLOCKS_TOTAL,
        inodeper_group: EXT4_INODE_COUNT,
        mtime: 1_717_200_000,
        wtime: 1_717_200_000,
        mnt_count: 1,
        max_mnt_count: 0xFFFF,
        magic: EXT4_SUPER_MAGIC,
        state: 1,
        errors: 1,
        minor_rev_level: 0,
        lastcheck: 0,
        checkinterval: 0,
        creator_os: 0,
        rev_level: 1,
        def_resuid: 0,
        def_resgid: 0,
        first_ino: 11,
        inode_size: EXT4_INODE_SIZE as u16,
        block_group_nr: 0,
        feature_compat: 0x003C,
        feature_incompat: 0x0002 | 0x0040 | 0x0004,
        feature_ro_compat: 0x0003,
        uuid,
        volume_name,
        last_mounted: [0; 64],
        algorithm_usage_bitmap: 0,
    };

    let _ = write_unaligned_to_slice(&mut buf, &sb);
    buf[224..228].copy_from_slice(&EXT4_JOURNAL_INO.to_le_bytes());
    let _ = write_block(EXT4_SUPERBLOCK_BLOCK, &buf);
}

fn write_group_desc() {
    let mut buf = [0u8; EXT4_BLOCK_SIZE];
    let gd = Ext4GroupDesc {
        bg_block_bitmap_lo: EXT4_BLOCK_BITMAP_BLOCK,
        bg_inode_bitmap_lo: EXT4_INODE_BITMAP_BLOCK,
        bg_inode_table_lo: EXT4_INODE_TABLE_BLOCK,
        bg_free_blocks_count_lo: 6988,
        bg_free_inodes_count_lo: 222,
        bg_used_dirs_count_lo: 20,
        bg_flags: 0,
        bg_exclude_bitmap_lo: 0,
        bg_block_bitmap_csum_lo: 0,
        bg_inode_bitmap_csum_lo: 0,
        bg_itable_unused_lo: 0,
        bg_checksum: 0,
    };
    let _ = write_unaligned_to_slice(&mut buf, &gd);
    let _ = write_block(EXT4_GROUP_DESC_BLOCK, &buf);
}

fn write_bitmaps() {
    let mut buf = [0u8; EXT4_BLOCK_SIZE];
    for b in 0..=EXT4_USED_BLOCKS_END {
        buf[(b / 8) as usize] |= 1u8 << (b % 8);
    }
    let _ = write_block(EXT4_BLOCK_BITMAP_BLOCK, &buf);

    buf.fill(0);
    buf[0] = 0xFF;
    buf[1] = 0xFF;
    buf[2] = 0xFF;
    buf[3] = 0xFF;
    buf[4] = 0x03;
    for byte in &mut buf[(EXT4_INODE_COUNT as usize / 8)..] {
        *byte = 0xFF;
    }
    let _ = write_block(EXT4_INODE_BITMAP_BLOCK, &buf);
}

/// Записывает таблицу inode поблочно (1 КиБ), чтобы избежать буфера 64 КиБ в .bss.
fn write_inode_table() {
    for blk_idx in 0..EXT4_INODE_TABLE_BLOCKS {
        let mut block_buf = [0u8; EXT4_BLOCK_SIZE];
        let base_ino = blk_idx * EXT4_INODES_PER_BLOCK + 1;
        let end_ino = base_ino + EXT4_INODES_PER_BLOCK;

        for m in MKFS_INODES {
            if m.ino >= base_ino && m.ino < end_ino {
                let slot = ((m.ino - base_ino) as usize) * EXT4_INODE_SIZE;
                let mut inode = Ext4Inode::zeroed();
                inode.i_mode = m.mode;
                inode.i_size_lo = m.size;
                inode.i_links_count = m.links;
                inode.i_blocks_lo = if m.blocks > 0 { m.blocks * 2 } else { 2 };
                set_extent(&mut inode, m.block, m.blocks);
                let _ = write_unaligned_to_slice(&mut block_buf[slot..], &inode);
            }
        }
        let _ = write_block(EXT4_INODE_TABLE_BLOCK + blk_idx, &block_buf);
    }
}

fn write_directories() -> Result<(), i32> {
    dir_format(
        EXT4_ROOT_DIR_BLOCK,
        EXT4_ROOT_INO,
        EXT4_ROOT_INO,
        &[b"boot", b"system", b"apps", b"config", b"home"],
        &[12, 15, 19, 22, 33],
        &[2, 2, 2, 2, 2],
    )?;
    dir_format(1126, 11, 2, &[], &[], &[])?;
    dir_format(1127, 12, 2, &[b"kernel.elf", b"initrd.img"], &[13, 14], &[1, 1])?;
    dir_format(1130, 15, 2, &[b"bin", b"lib"], &[16, 17], &[2, 2])?;
    dir_format(1131, 16, 15, &[], &[], &[])?;
    dir_format(1132, 17, 15, &[], &[], &[])?;
    dir_format(1134, 19, 2, &[b"core", b"GUI"], &[20, 21], &[2, 2])?;
    dir_format(1135, 20, 19, &[], &[], &[])?;
    dir_format(1136, 21, 19, &[], &[], &[])?;
    dir_format(1137, 22, 2, &[b"network.conf"], &[23], &[1])?;
    dir_format(1148, 33, 2, &[b"user"], &[34], &[2])?;
    dir_format(1149, 34, 33, &[], &[], &[])?;
    Ok(())
}

pub fn mkfs_ext4() {
    wipe_blocks();
    write_superblock();
    write_group_desc();
    write_bitmaps();
    write_inode_table();
    journal_format();
    let _ = write_directories();
}
