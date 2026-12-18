pub mod alloc;
pub mod dir;
pub mod ffi;
pub mod file;
pub mod inode;
pub mod io;
pub mod journal;
pub mod namei;
pub mod types;

pub const EXT4_BLOCK_SIZE: usize = 1024;
pub const EXT4_SECTORS_PER_BLOCK: u64 = 2;
pub const EXT4_BLOCKS_TOTAL: u32 = 8192;
pub const EXT4_MAX_FILE_SIZE: usize = 1024 * 1024;

pub const EXT4_INODE_SIZE: usize = 256;
pub const EXT4_INODES_PER_BLOCK: u32 = (EXT4_BLOCK_SIZE / EXT4_INODE_SIZE) as u32;
pub const EXT4_INODE_COUNT: u32 = 256;

pub const EXT4_SUPERBLOCK_BLOCK: u32 = 1;
pub const EXT4_GROUP_DESC_BLOCK: u32 = 2;
pub const EXT4_BLOCK_BITMAP_BLOCK: u32 = 3;
pub const EXT4_INODE_BITMAP_BLOCK: u32 = 4;
pub const EXT4_INODE_TABLE_BLOCK: u32 = 5;
pub const EXT4_INODE_TABLE_BLOCKS: u32 = 64;

pub const EXT4_JOURNAL_BLOCK: u32 = 69;
pub const EXT4_JOURNAL_BLOCKS: u32 = 1056;
pub const EXT4_ROOT_DIR_BLOCK: u32 = 1125;

pub const EXT4_ALLOC_START_BLOCK: u32 = 1150;
pub const EXT4_USED_BLOCKS_END: u32 = 1205;
pub const EXT4_MKFS_WIPE_BLOCKS: u32 = 1250;

pub const EXT4_ROOT_INO: u32 = 2;
pub const EXT4_JOURNAL_INO: u32 = 8;
pub const EXT4_FIRST_FREE_INO: u32 = 35;

pub const EXT4_SUPER_MAGIC: u16 = 0xEF53;
pub const EXT4_EXT_MAGIC: u16 = 0xF30A;

pub const EXT4_S_IFMT: u16 = 0xF000;
pub const EXT4_S_IFDIR: u16 = 0x4000;
pub const EXT4_MODE_FILE: u16 = 0x81A4;
pub const EXT4_MODE_FILE_PRIVATE: u16 = 0x8180;
pub const EXT4_MODE_DIR: u16 = 0x41ED;

pub const EXT4_FT_REG: u8 = 1;
pub const EXT4_FT_DIR: u8 = 2;

pub const EXT4_EXTENTS_FL: u32 = 0x0008_0000;
pub const EXT4_DIRENT_HEADER: usize = 8;

/// Коды ошибок ext4 (совместимые с C ABI).
#[derive(Copy, Clone, Debug, Eq, PartialEq)]
#[repr(i32)]
pub enum Ext4Error {
    NoParent = -1,
    ParentInode = -2,
    ParentBlock = -3,
    DirRead = -4,
    FileInode = -5,
    DiskWrite = -6,
    InodeWrite = -7,
    DirFull = -12,
    NoInode = -14,
    BadName = -15,
    NoBlock = -16,
    TooBig = -17,
    NotDir = -20,
    DirNotEmpty = -21,
}

impl Ext4Error {
    pub const fn code(self) -> i32 {
        self as i32
    }
}

pub const EXT4_E_NOENT: i32 = -1;
pub const EXT4_E_IO: i32 = -2;
pub const EXT4_E_ISDIR: i32 = -3;

pub use dir::{ext4_cat, ext4_list_dir, ext4_ls};
pub use file::{ext4_create_dir, ext4_create_file, ext4_get_inode_meta, ext4_read_file_to_buffer, ext4_remove, ext4_set_inode_meta};
pub use namei::{ext4_find_inode_by_path, ext4_is_dir, ext4_split_path};
