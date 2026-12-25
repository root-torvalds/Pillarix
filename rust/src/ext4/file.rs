use super::alloc::{alloc_block, alloc_blocks, alloc_inode, bitmap_clear_bit, free_blocks};
use super::dir::{dir_add_entry, dir_format, dir_has_room, dir_lookup, read_dir_entry};
use super::inode::{inode_first_block, parse_extents, read_inode, set_extent, write_inode};
use super::io::{read_block, write_block};
use super::namei::{ext4_find_inode_by_path, ext4_split_path, load_dir};
use super::types::Ext4Inode;
use super::{
    EXT4_ALLOC_START_BLOCK, EXT4_BLOCK_BITMAP_BLOCK, EXT4_BLOCK_SIZE, EXT4_DIRENT_HEADER,
    EXT4_E_IO, EXT4_E_ISDIR, EXT4_E_NOENT, EXT4_FT_DIR, EXT4_FT_REG, EXT4_INODE_BITMAP_BLOCK,
    EXT4_MAX_FILE_SIZE, EXT4_MODE_DIR, EXT4_SECTORS_PER_BLOCK, EXT4_S_IFDIR, EXT4_S_IFMT,
    Ext4Error,
};
use crate::ffi::kprint_str;

fn file_size_in_block(inode: &Ext4Inode, data: &[u8; EXT4_BLOCK_SIZE]) -> usize {
    let sz = inode.i_size_lo as usize;
    if sz != 0 && sz <= EXT4_BLOCK_SIZE {
        return sz;
    }
    let mut last = 0usize;
    for (i, &b) in data.iter().enumerate() {
        if b != 0 {
            last = i + 1;
        }
    }
    last
}

pub fn cat_impl(path: &str, x: i32, y: i32) -> i32 {
    let Some(ino) = ext4_find_inode_by_path(path) else {
        kprint_str("cat: No such file or directory", x, y, 255, 80, 80, 255);
        return 1;
    };
    let Some(inode) = read_inode(ino) else {
        kprint_str("cat: Failed to read inode", x, y, 255, 80, 80, 255);
        return 1;
    };
    let Some(block) = inode_first_block(&inode) else {
        kprint_str("cat: File has no blocks", x, y, 255, 80, 80, 255);
        return 1;
    };

    let mut data = [0u8; EXT4_BLOCK_SIZE];
    if !read_block(block, &mut data) {
        kprint_str("cat: Failed to read block", x, y, 255, 80, 80, 255);
        return EXT4_E_IO;
    }
    let size = file_size_in_block(&inode, &data);
    if size == 0 {
        kprint_str("cat: File is empty", x, y, 255, 255, 0, 255);
        return 1;
    }

    const LINE_HEIGHT: i32 = 20;
    let mut lines = 0i32;
    let mut line = [0u8; 255];
    let mut line_len = 0usize;

    for &b in &data[..size] {
        if b == b'\n' || line_len >= 254 {
            if let Ok(s) = core::str::from_utf8(&line[..line_len]) {
                kprint_str(s, x, y + lines * LINE_HEIGHT, 255, 255, 255, 255);
            }
            lines += 1;
            line_len = 0;
        } else if (32..=126).contains(&b) {
            line[line_len] = b;
            line_len += 1;
        }
    }

    if line_len > 0 {
        if let Ok(s) = core::str::from_utf8(&line[..line_len]) {
            kprint_str(s, x, y + lines * LINE_HEIGHT, 255, 255, 255, 255);
        }
        lines += 1;
    }

    if lines > 0 { lines } else { 1 }
}

pub fn ext4_read_file_to_buffer(path: &str, out: &mut [u8]) -> i32 {
    let Some(ino) = ext4_find_inode_by_path(path) else {
        return EXT4_E_NOENT;
    };
    let Some(inode) = read_inode(ino) else {
        return EXT4_E_IO;
    };
    if (inode.i_mode & EXT4_S_IFMT) == EXT4_S_IFDIR {
        return EXT4_E_ISDIR;
    }

    let Some((_, exts, ext_count)) = parse_extents(&inode) else {
        return 0;
    };

    let mut target_size = inode.i_size_lo as usize;
    if target_size == 0 {
        return 0;
    }
    target_size = target_size.min(out.len());

    let mut total_read = 0usize;
    let mut block_buf = [0u8; EXT4_BLOCK_SIZE];

    for ext in exts.iter().take(ext_count) {
        if total_read >= target_size {
            break;
        }
        let start_blk = ext.e_ee_start_lo;
        let num_blks = ext.e_ee_len as u32;

        for b in 0..num_blks {
            if total_read >= target_size {
                break;
            }
            block_buf.fill(0);
            if !read_block(start_blk + b, &mut block_buf) {
                return if total_read > 0 {
                    total_read as i32
                } else {
                    EXT4_E_IO
                };
            }
            let chunk = (target_size - total_read).min(EXT4_BLOCK_SIZE);
            out[total_read..total_read + chunk].copy_from_slice(&block_buf[..chunk]);
            total_read += chunk;
        }
    }

    total_read as i32
}

fn write_blocks_data(start_blk: u32, num_blocks: u32, data: &[u8]) -> bool {
    let mut buf = [0u8; EXT4_BLOCK_SIZE];
    for b in 0..num_blocks {
        buf.fill(0);
        let off = (b as usize) * EXT4_BLOCK_SIZE;
        if off < data.len() {
            let chunk = (data.len() - off).min(EXT4_BLOCK_SIZE);
            buf[..chunk].copy_from_slice(&data[off..off + chunk]);
        }
        if !write_block(start_blk + b, &buf) {
            return false;
        }
    }
    true
}

fn overwrite_file(ino: u32, mode: u16, data: &[u8]) -> i32 {
    let Some(mut inode) = read_inode(ino) else {
        return Ext4Error::FileInode.code();
    };
    let len = data.len();
    let num_blocks = ((len + EXT4_BLOCK_SIZE - 1) / EXT4_BLOCK_SIZE).max(1) as u32;

    if let Some((_, exts, count)) = parse_extents(&inode) {
        for ext in exts.iter().take(count) {
            if let Err(e) = free_blocks(ext.e_ee_start_lo, ext.e_ee_len as u32) {
                return e;
            }
        }
    }

    let Some(start_blk) = alloc_blocks(num_blocks) else {
        return Ext4Error::NoBlock.code();
    };

    if !write_blocks_data(start_blk, num_blocks, data) {
        return Ext4Error::DiskWrite.code();
    }

    inode.i_mode = mode;
    inode.i_size_lo = len as u32;
    inode.i_links_count = 1;
    inode.i_blocks_lo = num_blocks * (EXT4_SECTORS_PER_BLOCK as u32);
    set_extent(&mut inode, start_blk, num_blocks);

    if !write_inode(ino, &inode) {
        return Ext4Error::InodeWrite.code();
    }
    0
}

pub fn ext4_create_file(path: &str, name: &str, mode: u16, data: &[u8]) -> i32 {
    if name.is_empty() {
        return Ext4Error::BadName.code();
    }
    if data.len() > EXT4_MAX_FILE_SIZE {
        return Ext4Error::TooBig.code();
    }
    let Some(dir_ino) = ext4_find_inode_by_path(path) else {
        return Ext4Error::NoParent.code();
    };

    let mut dir_buf = [0u8; EXT4_BLOCK_SIZE];
    let (mut dir_inode, dir_block) = match load_dir(dir_ino, &mut dir_buf) {
        Ok(v) => v,
        Err(e) => return e.code(),
    };

    if let Some(existing) = dir_lookup(&dir_buf, name.as_bytes()) {
        return overwrite_file(existing, mode, data);
    }

    if !dir_has_room(&dir_buf, name.len()) {
        return Ext4Error::DirFull.code();
    }

    let num_blocks = ((data.len() + EXT4_BLOCK_SIZE - 1) / EXT4_BLOCK_SIZE).max(1) as u32;
    let Some(ino) = alloc_inode() else {
        return Ext4Error::NoInode.code();
    };
    let Some(start_blk) = alloc_blocks(num_blocks) else {
        return Ext4Error::NoBlock.code();
    };

    if !write_blocks_data(start_blk, num_blocks, data) {
        return Ext4Error::DiskWrite.code();
    }

    let mut inode = Ext4Inode::zeroed();
    inode.i_mode = mode;
    inode.i_size_lo = data.len() as u32;
    inode.i_links_count = 1;
    inode.i_blocks_lo = num_blocks * (EXT4_SECTORS_PER_BLOCK as u32);
    set_extent(&mut inode, start_blk, num_blocks);
    if !write_inode(ino, &inode) {
        return Ext4Error::InodeWrite.code();
    }

    let added = dir_add_entry(&mut dir_buf, name.as_bytes(), ino, EXT4_FT_REG);
    if !write_block(dir_block, &dir_buf) {
        return Ext4Error::DiskWrite.code();
    }

    dir_inode.i_size_lo = dir_inode.i_size_lo.saturating_add(added as u32);
    if !write_inode(dir_ino, &dir_inode) {
        return Ext4Error::InodeWrite.code();
    }
    0
}

pub fn ext4_create_dir(path: &str, name: &str) -> i32 {
    if name.is_empty() {
        return Ext4Error::BadName.code();
    }
    let Some(dir_ino) = ext4_find_inode_by_path(path) else {
        return Ext4Error::NoParent.code();
    };

    let mut dir_buf = [0u8; EXT4_BLOCK_SIZE];
    let (mut dir_inode, dir_block) = match load_dir(dir_ino, &mut dir_buf) {
        Ok(v) => v,
        Err(e) => return e.code(),
    };

    if dir_lookup(&dir_buf, name.as_bytes()).is_some() {
        return Ext4Error::BadName.code();
    }
    if !dir_has_room(&dir_buf, name.len()) {
        return Ext4Error::DirFull.code();
    }

    let Some(ino) = alloc_inode() else {
        return Ext4Error::NoInode.code();
    };
    let Some(block) = alloc_block() else {
        return Ext4Error::NoBlock.code();
    };

    if let Err(e) = dir_format(block, ino, dir_ino, &[], &[], &[]) {
        return e;
    }

    let mut inode = Ext4Inode::zeroed();
    inode.i_mode = EXT4_MODE_DIR;
    inode.i_size_lo = EXT4_BLOCK_SIZE as u32;
    inode.i_links_count = 2;
    inode.i_blocks_lo = 2;
    set_extent(&mut inode, block, 1);
    if !write_inode(ino, &inode) {
        return Ext4Error::InodeWrite.code();
    }

    let added = dir_add_entry(&mut dir_buf, name.as_bytes(), ino, EXT4_FT_DIR);
    if !write_block(dir_block, &dir_buf) {
        return Ext4Error::DiskWrite.code();
    }

    dir_inode.i_size_lo = dir_inode.i_size_lo.saturating_add(added as u32);
    dir_inode.i_links_count = dir_inode.i_links_count.saturating_add(1);
    if !write_inode(dir_ino, &dir_inode) {
        return Ext4Error::InodeWrite.code();
    }
    0
}

pub fn ext4_remove(path: &str) -> i32 {
    if !path.starts_with('/') || path.len() <= 1 {
        return Ext4Error::BadName.code();
    }
    let (dir_path, name) = ext4_split_path(path);
    if name.is_empty() || name == "." || name == ".." {
        return Ext4Error::BadName.code();
    }

    let Some(dir_ino) = ext4_find_inode_by_path(dir_path) else {
        return Ext4Error::NoParent.code();
    };
    let mut dir_buf = [0u8; EXT4_BLOCK_SIZE];
    let (mut dir_inode, dir_block) = match load_dir(dir_ino, &mut dir_buf) {
        Ok(v) => v,
        Err(e) => return e.code(),
    };

    let Some(target_ino) = dir_lookup(&dir_buf, name.as_bytes()) else {
        return EXT4_E_NOENT;
    };
    let Some(target) = read_inode(target_ino) else {
        return Ext4Error::FileInode.code();
    };

    let is_dir = (target.i_mode & EXT4_S_IFMT) == EXT4_S_IFDIR;
    if is_dir {
        if let Some(tblk) = inode_first_block(&target) {
            let mut tbuf = [0u8; EXT4_BLOCK_SIZE];
            if !read_block(tblk, &mut tbuf) {
                return EXT4_E_IO;
            }
            let mut off = 0usize;
            let mut entries = 0usize;
            while let Some(de) = read_dir_entry(&tbuf, off) {
                entries += 1;
                off += de.rec_len;
            }
            if entries > 2 {
                return Ext4Error::DirNotEmpty.code();
            }
        }
    }

    let mut off = 0usize;
    let mut prev_off = 0usize;
    let mut found: Option<(usize, usize)> = None;
    while let Some(de) = read_dir_entry(&dir_buf, off) {
        if de.inode == target_ino && de.name == name.as_bytes() {
            if off > 0 {
                found = Some((prev_off, de.rec_len));
            }
            break;
        }
        prev_off = off;
        off += de.rec_len;
    }

    let Some((prev, del_rec_len)) = found else {
        return EXT4_E_NOENT;
    };
    let prev_rec_len = u16::from_le_bytes([dir_buf[prev + 4], dir_buf[prev + 5]]) as usize;
    let merged = (prev_rec_len + del_rec_len) as u16;
    dir_buf[prev + 4..prev + 6].copy_from_slice(&merged.to_le_bytes());
    dir_buf[off..off + EXT4_DIRENT_HEADER].fill(0);

    if !write_block(dir_block, &dir_buf) {
        return Ext4Error::DiskWrite.code();
    }

    if is_dir && dir_inode.i_links_count > 0 {
        dir_inode.i_links_count -= 1;
        if !write_inode(dir_ino, &dir_inode) {
            return Ext4Error::InodeWrite.code();
        }
    }

    if let Some((_, exts, count)) = parse_extents(&target) {
        for ext in exts.iter().take(count) {
            for b in 0..ext.e_ee_len as u32 {
                let blk = ext.e_ee_start_lo + b;
                if blk >= EXT4_ALLOC_START_BLOCK {
                    if let Err(e) = bitmap_clear_bit(EXT4_BLOCK_BITMAP_BLOCK, blk) {
                        return e;
                    }
                }
            }
        }
    }

    let zero_inode = Ext4Inode::zeroed();
    if !write_inode(target_ino, &zero_inode) {
        return Ext4Error::InodeWrite.code();
    }
    if target_ino > 0 {
        if let Err(e) = bitmap_clear_bit(EXT4_INODE_BITMAP_BLOCK, target_ino - 1) {
            return e;
        }
    }
    0
}

pub fn ext4_get_inode_meta(path: &str) -> Option<(u32, u16, u16, u16)> {
    let ino = ext4_find_inode_by_path(path)?;
    let inode = read_inode(ino)?;
    Some((ino, inode.i_mode, inode.i_uid, inode.i_gid))
}

pub fn ext4_set_inode_meta(path: &str, mode: Option<u16>, uid: Option<u16>, gid: Option<u16>) -> i32 {
    let Some(ino) = ext4_find_inode_by_path(path) else {
        return EXT4_E_NOENT;
    };
    let Some(mut inode) = read_inode(ino) else {
        return EXT4_E_IO;
    };
    if let Some(m) = mode {
        inode.i_mode = (inode.i_mode & EXT4_S_IFMT) | (m & 0o7777);
    }
    if let Some(u) = uid {
        inode.i_uid = u;
    }
    if let Some(g) = gid {
        inode.i_gid = g;
    }
    if write_inode(ino, &inode) { 0 } else { EXT4_E_IO }
}
