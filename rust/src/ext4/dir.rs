use super::inode::{inode_first_block, read_inode};
use super::io::{read_block, write_block};
use super::namei::ext4_find_inode_by_path;
use super::types::Ext4DirItem;
use super::{
    EXT4_BLOCK_SIZE, EXT4_DIRENT_HEADER, EXT4_E_IO, EXT4_E_NOENT, EXT4_FT_DIR, EXT4_S_IFDIR,
    EXT4_S_IFMT,
};
use crate::ffi::kprint_str;

#[inline]
pub fn entry_len(name_len: usize) -> usize {
    (EXT4_DIRENT_HEADER + name_len + 3) & !3usize
}

/// Чтение записи каталога по смещению `offset` с проверкой границ.
pub struct DirEntryView<'a> {
    pub offset: usize,
    pub inode: u32,
    pub rec_len: usize,
    pub name: &'a [u8],
    pub file_type: u8,
}

pub fn read_dir_entry(buf: &[u8; EXT4_BLOCK_SIZE], offset: usize) -> Option<DirEntryView<'_>> {
    if offset + EXT4_DIRENT_HEADER > EXT4_BLOCK_SIZE {
        return None;
    }
    let inode = u32::from_le_bytes(buf[offset..offset + 4].try_into().ok()?);
    let rec_len = u16::from_le_bytes(buf[offset + 4..offset + 6].try_into().ok()?) as usize;
    let name_len = buf[offset + 6] as usize;
    let file_type = buf[offset + 7];

    if inode == 0 || rec_len < EXT4_DIRENT_HEADER || offset + rec_len > EXT4_BLOCK_SIZE {
        return None;
    }
    if EXT4_DIRENT_HEADER + name_len > rec_len {
        return None;
    }
    let name = &buf[offset + EXT4_DIRENT_HEADER..offset + EXT4_DIRENT_HEADER + name_len];
    Some(DirEntryView {
        offset,
        inode,
        rec_len,
        name,
        file_type,
    })
}

fn last_entry_offset(buf: &[u8; EXT4_BLOCK_SIZE]) -> usize {
    let mut offset = 0usize;
    let mut last = 0usize;
    while let Some(de) = read_dir_entry(buf, offset) {
        last = offset;
        offset += de.rec_len;
    }
    last
}

pub fn dir_lookup(dir_buf: &[u8; EXT4_BLOCK_SIZE], name: &[u8]) -> Option<u32> {
    let mut offset = 0usize;
    while let Some(de) = read_dir_entry(dir_buf, offset) {
        if de.name == name {
            return Some(de.inode);
        }
        offset += de.rec_len;
    }
    None
}

pub fn dir_has_room(dir_buf: &[u8; EXT4_BLOCK_SIZE], name_len: usize) -> bool {
    if name_len > 255 {
        return false;
    }
    let last = last_entry_offset(dir_buf);
    let Some(de) = read_dir_entry(dir_buf, last) else {
        return entry_len(name_len) <= EXT4_BLOCK_SIZE;
    };
    let free_from = last + entry_len(de.name.len());
    free_from + entry_len(name_len) <= EXT4_BLOCK_SIZE
}

fn put_entry(
    buf: &mut [u8; EXT4_BLOCK_SIZE],
    offset: usize,
    ino: u32,
    file_type: u8,
    name: &[u8],
    rec_len: usize,
) -> usize {
    let name_len = name.len().min(255);
    buf[offset..offset + 4].copy_from_slice(&ino.to_le_bytes());
    buf[offset + 4..offset + 6].copy_from_slice(&(rec_len as u16).to_le_bytes());
    buf[offset + 6] = name_len as u8;
    buf[offset + 7] = file_type;
    let name_start = offset + EXT4_DIRENT_HEADER;
    buf[name_start..name_start + name_len].copy_from_slice(&name[..name_len]);
    offset + rec_len
}

pub fn dir_add_entry(
    dir_buf: &mut [u8; EXT4_BLOCK_SIZE],
    name: &[u8],
    ino: u32,
    file_type: u8,
) -> usize {
    let name_len = name.len().min(255);
    let last = last_entry_offset(dir_buf);
    let tail_name_len = read_dir_entry(dir_buf, last)
        .map(|de| de.name.len())
        .unwrap_or(0);
    let tail_packed_len = entry_len(tail_name_len);
    let new_offset = last + tail_packed_len;

    // Previous last entry yields the tail of the block to the new one
    dir_buf[last + 4..last + 6].copy_from_slice(&(tail_packed_len as u16).to_le_bytes());

    let rec_len = EXT4_BLOCK_SIZE - new_offset;
    let _ = put_entry(dir_buf, new_offset, ino, file_type, &name[..name_len], rec_len);
    entry_len(name_len)
}

pub fn dir_format(
    block: u32,
    self_ino: u32,
    parent_ino: u32,
    names: &[&[u8]],
    inodes: &[u32],
    types: &[u8],
) -> Result<(), i32> {
    let mut buf = [0u8; EXT4_BLOCK_SIZE];
    let mut offset = 0usize;

    let dot_rec = if names.is_empty() {
        entry_len(1)
    } else {
        entry_len(1)
    };
    offset = put_entry(&mut buf, offset, self_ino, EXT4_FT_DIR, b".", dot_rec);

    let dotdot_rec = if names.is_empty() {
        EXT4_BLOCK_SIZE - offset
    } else {
        entry_len(2)
    };
    offset = put_entry(&mut buf, offset, parent_ino, EXT4_FT_DIR, b"..", dotdot_rec);

    for i in 0..names.len() {
        let len = names[i].len().min(255);
        let rec_len = if i == names.len() - 1 {
            EXT4_BLOCK_SIZE - offset
        } else {
            entry_len(len)
        };
        offset = put_entry(&mut buf, offset, inodes[i], types[i], names[i], rec_len);
    }

    if !write_block(block, &buf) {
        return Err(EXT4_E_IO);
    }
    Ok(())
}

pub fn ext4_ls(path: &str, x: i32, y: i32) -> i32 {
    let Some(ino) = ext4_find_inode_by_path(path) else {
        kprint_str("ls: No such file or directory", x, y, 255, 255, 255, 255);
        return 1;
    };
    let Some(inode) = read_inode(ino) else {
        kprint_str("ls: failed to read inode", x, y, 255, 255, 255, 255);
        return 1;
    };

    if (inode.i_mode & EXT4_S_IFMT) != EXT4_S_IFDIR {
        kprint_str(path, x, y, 255, 255, 255, 255);
        return 1;
    }

    let Some(block) = inode_first_block(&inode) else {
        return 0;
    };
    let mut dir_buf = [0u8; EXT4_BLOCK_SIZE];
    if !read_block(block, &mut dir_buf) {
        return 0;
    }

    const LINE_HEIGHT: i32 = 20;
    let mut lines = 0i32;
    let mut offset = 0usize;

    while let Some(de) = read_dir_entry(&dir_buf, offset) {
        let mut line = [0u8; 258];
        let n = de.name.len().min(255);
        line[..n].copy_from_slice(&de.name[..n]);
        let mut total = n;
        if de.file_type == EXT4_FT_DIR {
            line[total] = b'/';
            total += 1;
        }
        if let Ok(s) = core::str::from_utf8(&line[..total]) {
            kprint_str(s, x, y + lines * LINE_HEIGHT, 255, 255, 255, 255);
        }
        lines += 1;
        offset += de.rec_len;
    }
    lines
}

pub fn ext4_cat(path: &str, x: i32, y: i32) -> i32 {
    super::file::cat_impl(path, x, y)
}

pub fn ext4_list_dir(path: &str, out: &mut [Ext4DirItem]) -> i32 {
    let Some(ino) = ext4_find_inode_by_path(path) else {
        return EXT4_E_NOENT;
    };
    let Some(inode) = read_inode(ino) else {
        return EXT4_E_IO;
    };
    if (inode.i_mode & EXT4_S_IFMT) != EXT4_S_IFDIR {
        return -20;
    }

    let Some(block) = inode_first_block(&inode) else {
        return 0;
    };
    let mut dir_buf = [0u8; EXT4_BLOCK_SIZE];
    if !read_block(block, &mut dir_buf) {
        return EXT4_E_IO;
    }

    let mut count = 0usize;
    let mut offset = 0usize;
    while count < out.len() {
        let Some(de) = read_dir_entry(&dir_buf, offset) else {
            break;
        };
        let n = de.name.len().min(255);
        out[count] = Ext4DirItem::zeroed();
        out[count].name[..n].copy_from_slice(&de.name[..n]);
        out[count].name[n] = 0;
        out[count].file_type = de.file_type;
        count += 1;
        offset += de.rec_len;
    }
    count as i32
}
