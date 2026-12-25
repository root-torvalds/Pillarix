use super::io::{read_block, write_block};
use super::{
    EXT4_ALLOC_START_BLOCK, EXT4_BLOCKS_TOTAL, EXT4_BLOCK_BITMAP_BLOCK, EXT4_BLOCK_SIZE,
    EXT4_E_IO, EXT4_FIRST_FREE_INO, EXT4_INODE_BITMAP_BLOCK, EXT4_INODE_COUNT,
};

pub fn alloc_block() -> Option<u32> {
    alloc_blocks(1)
}

/// Выделяет `count` непрерывных свободных блоков данных.
pub fn alloc_blocks(count: u32) -> Option<u32> {
    if count == 0 {
        return None;
    }

    let mut bitmap = [0u8; EXT4_BLOCK_SIZE];
    if !read_block(EXT4_BLOCK_BITMAP_BLOCK, &mut bitmap) {
        return None;
    }

    let mut run_start = 0u32;
    let mut run_len = 0u32;

    for b in EXT4_ALLOC_START_BLOCK..EXT4_BLOCKS_TOTAL {
        let byte_idx = (b / 8) as usize;
        let mask = 1u8 << (b % 8);
        if (bitmap[byte_idx] & mask) != 0 {
            run_len = 0;
            continue;
        }
        if run_len == 0 {
            run_start = b;
        }
        run_len += 1;
        if run_len == count {
            for k in 0..count {
                let blk = run_start + k;
                bitmap[(blk / 8) as usize] |= 1u8 << (blk % 8);
            }
            if !write_block(EXT4_BLOCK_BITMAP_BLOCK, &bitmap) {
                return None;
            }
            return Some(run_start);
        }
    }
    None
}

/// Освобождает `count` непрерывных блоков данных.
pub fn free_blocks(start: u32, count: u32) -> Result<(), i32> {
    if count == 0 {
        return Ok(());
    }

    let mut bitmap = [0u8; EXT4_BLOCK_SIZE];
    if !read_block(EXT4_BLOCK_BITMAP_BLOCK, &mut bitmap) {
        return Err(EXT4_E_IO);
    }

    for k in 0..count {
        let Some(blk) = start.checked_add(k) else { break };
        if (EXT4_ALLOC_START_BLOCK..EXT4_BLOCKS_TOTAL).contains(&blk) {
            bitmap[(blk / 8) as usize] &= !(1u8 << (blk % 8));
        }
    }
    if !write_block(EXT4_BLOCK_BITMAP_BLOCK, &bitmap) {
        return Err(EXT4_E_IO);
    }
    Ok(())
}

/// Выделяет свободный inode из битовой карты.
pub fn alloc_inode() -> Option<u32> {
    let mut bitmap = [0u8; EXT4_BLOCK_SIZE];
    if !read_block(EXT4_INODE_BITMAP_BLOCK, &mut bitmap) {
        return None;
    }

    for ino in EXT4_FIRST_FREE_INO..=EXT4_INODE_COUNT {
        let bit = ino - 1;
        let byte_idx = (bit / 8) as usize;
        let mask = 1u8 << (bit % 8);
        if (bitmap[byte_idx] & mask) != 0 {
            continue;
        }
        bitmap[byte_idx] |= mask;
        if !write_block(EXT4_INODE_BITMAP_BLOCK, &bitmap) {
            return None;
        }
        return Some(ino);
    }
    None
}

/// Сбрасывает бит в блоке битовой карты.
pub fn bitmap_clear_bit(bitmap_block: u32, bit_index: u32) -> Result<(), i32> {
    let byte_idx = (bit_index / 8) as usize;
    if byte_idx >= EXT4_BLOCK_SIZE {
        return Err(EXT4_E_IO);
    }
    let mut bm = [0u8; EXT4_BLOCK_SIZE];
    if !read_block(bitmap_block, &mut bm) {
        return Err(EXT4_E_IO);
    }
    bm[byte_idx] &= !(1u8 << (bit_index % 8));
    if !write_block(bitmap_block, &bm) {
        return Err(EXT4_E_IO);
    }
    Ok(())
}
