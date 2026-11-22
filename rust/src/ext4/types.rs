#[repr(C, packed)]
#[derive(Copy, Clone)]
pub struct Ext4Extent {
    pub e_ee_block: u32,
    pub e_ee_len: u16,
    pub e_ee_start_hi: u16,
    pub e_ee_start_lo: u32,
}

#[repr(C, packed)]
#[derive(Copy, Clone)]
pub struct Ext4ExtentHeader {
    pub eh_magic: u16,
    pub eh_entries: u16,
    pub eh_max: u16,
    pub eh_depth: u16,
    pub eh_generation: u32,
}

#[repr(C, packed)]
#[derive(Copy, Clone)]
pub struct Ext4SuperBlock {
    pub inodecount: u32,
    pub blockcount: u32,
    pub r_blocks_count: u32,
    pub free_blockcount: u32,
    pub free_inodecount: u32,
    pub first_data_block: u32,
    pub log_block_size: u32,
    pub log_frag_size: u32,
    pub blockper_group: u32,
    pub frags_per_group: u32,
    pub inodeper_group: u32,
    pub mtime: u32,
    pub wtime: u32,
    pub mnt_count: u16,
    pub max_mnt_count: u16,
    pub magic: u16,
    pub state: u16,
    pub errors: u16,
    pub minor_rev_level: u16,
    pub lastcheck: u32,
    pub checkinterval: u32,
    pub creator_os: u32,
    pub rev_level: u32,
    pub def_resuid: u16,
    pub def_resgid: u16,
    pub first_ino: u32,
    pub inode_size: u16,
    pub block_group_nr: u16,
    pub feature_compat: u32,
    pub feature_incompat: u32,
    pub feature_ro_compat: u32,
    pub uuid: [u8; 16],
    pub volume_name: [u8; 16],
    pub last_mounted: [u8; 64],
    pub algorithm_usage_bitmap: u32,
}

#[repr(C, packed)]
#[derive(Copy, Clone)]
pub struct Ext4GroupDesc {
    pub bg_block_bitmap_lo: u32,
    pub bg_inode_bitmap_lo: u32,
    pub bg_inode_table_lo: u32,
    pub bg_free_blocks_count_lo: u16,
    pub bg_free_inodes_count_lo: u16,
    pub bg_used_dirs_count_lo: u16,
    pub bg_flags: u16,
    pub bg_exclude_bitmap_lo: u32,
    pub bg_block_bitmap_csum_lo: u16,
    pub bg_inode_bitmap_csum_lo: u16,
    pub bg_itable_unused_lo: u16,
    pub bg_checksum: u16,
}

#[repr(C, packed)]
#[derive(Copy, Clone)]
pub struct Ext4Inode {
    pub i_mode: u16,
    pub i_uid: u16,
    pub i_size_lo: u32,
    pub i_atime: u32,
    pub i_ctime: u32,
    pub i_mtime: u32,
    pub i_dtime: u32,
    pub i_gid: u16,
    pub i_links_count: u16,
    pub i_blocks_lo: u32,
    pub i_flags: u32,
    pub i_osd1: u32,
    pub i_block: [u8; 60],
    pub i_generation: u32,
    pub i_file_acl_lo: u32,
    pub i_size_high: u32,
    pub i_obso_faddr: u32,
    pub i_blocks_high: u16,
    pub i_file_acl_high: u16,
    pub i_uid_high: u16,
    pub i_gid_high: u16,
    pub i_checksum_lo: u16,
    pub i_reserved: u16,
}

impl Default for Ext4Inode {
    fn default() -> Self {
        Self::zeroed()
    }
}

impl Ext4Inode {
    pub const fn zeroed() -> Self {
        Self {
            i_mode: 0,
            i_uid: 0,
            i_size_lo: 0,
            i_atime: 0,
            i_ctime: 0,
            i_mtime: 0,
            i_dtime: 0,
            i_gid: 0,
            i_links_count: 0,
            i_blocks_lo: 0,
            i_flags: 0,
            i_osd1: 0,
            i_block: [0; 60],
            i_generation: 0,
            i_file_acl_lo: 0,
            i_size_high: 0,
            i_obso_faddr: 0,
            i_blocks_high: 0,
            i_file_acl_high: 0,
            i_uid_high: 0,
            i_gid_high: 0,
            i_checksum_lo: 0,
            i_reserved: 0,
        }
    }
}

#[repr(C, packed)]
#[derive(Copy, Clone)]
pub struct Ext4DirItem {
    pub name: [u8; 256],
    pub file_type: u8,
}

impl Ext4DirItem {
    pub const fn zeroed() -> Self {
        Self {
            name: [0; 256],
            file_type: 0,
        }
    }
}

/// Безопасное чтение `T` из среза байт без требований к выравниванию.
pub fn read_unaligned_from_slice<T: Copy>(bytes: &[u8]) -> Option<T> {
    if bytes.len() < core::mem::size_of::<T>() {
        return None;
    }
    Some(unsafe { core::ptr::read_unaligned(bytes.as_ptr() as *const T) })
}

/// Безопасная запись `T` в срез байт без требований к выравниванию.
pub fn write_unaligned_to_slice<T: Copy>(bytes: &mut [u8], val: &T) -> bool {
    if bytes.len() < core::mem::size_of::<T>() {
        return false;
    }
    unsafe {
        core::ptr::write_unaligned(bytes.as_mut_ptr() as *mut T, *val);
    }
    true
}
