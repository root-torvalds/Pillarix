use super::dir::dir_lookup;
use super::inode::{inode_first_block, read_inode};
use super::io::read_block;
use super::types::Ext4Inode;
use super::{EXT4_BLOCK_SIZE, EXT4_ROOT_INO, EXT4_S_IFDIR, EXT4_S_IFMT, Ext4Error};

/// Разбивает путь на родительский каталог и имя файла: `"/a/b.txt"` -> `("/a", "b.txt")`.
pub fn ext4_split_path(full_path: &str) -> (&str, &str) {
    if full_path.is_empty() {
        return ("/", "");
    }
    match full_path.rfind('/') {
        None => ("/", full_path),
        Some(0) => ("/", &full_path[1..]),
        Some(pos) => (&full_path[..pos], &full_path[pos + 1..]),
    }
}

pub fn load_dir(
    dir_ino: u32,
    buf: &mut [u8; EXT4_BLOCK_SIZE],
) -> Result<(Ext4Inode, u32), Ext4Error> {
    let inode = read_inode(dir_ino).ok_or(Ext4Error::ParentInode)?;
    let block = inode_first_block(&inode).ok_or(Ext4Error::ParentBlock)?;
    if !read_block(block, buf) {
        return Err(Ext4Error::DirRead);
    }
    Ok((inode, block))
}

/// Итеративный поиск inode по пути (без переполнения стека ядра).
pub fn ext4_find_inode_by_path(path: &str) -> Option<u32> {
    if !path.starts_with('/') {
        return None;
    }
    if path == "/" {
        return Some(EXT4_ROOT_INO);
    }

    let mut current_ino = EXT4_ROOT_INO;
    let mut dir_buf = [0u8; EXT4_BLOCK_SIZE];

    for component in path.split('/').filter(|c| !c.is_empty()) {
        let (_, _) = load_dir(current_ino, &mut dir_buf).ok()?;
        current_ino = dir_lookup(&dir_buf, component.as_bytes())?;
    }
    Some(current_ino)
}

pub fn ext4_is_dir(path: &str) -> bool {
    let Some(ino) = ext4_find_inode_by_path(path) else {
        return false;
    };
    let Some(inode) = read_inode(ino) else {
        return false;
    };
    (inode.i_mode & EXT4_S_IFMT) == EXT4_S_IFDIR
}
