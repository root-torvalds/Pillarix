#define PX_USER_GFX
#include "../px.h"
#include "drv_proto.h"

#define EXT4_BLOCK_SIZE         1024
#define EXT4_SECTORS_PER_BLOCK  2
#define EXT4_BLOCKS_TOTAL       8192
#define EXT4_INODE_SIZE         256
#define EXT4_INODE_COUNT        256

#define BLK_SUPERBLOCK          1
#define BLK_GROUP_DESC          2
#define BLK_BLOCK_BITMAP        3
#define BLK_INODE_BITMAP        4
#define BLK_INODE_TABLE         5
#define BLK_JOURNAL             69
#define JOURNAL_BLOCKS          1056
#define BLK_ROOT_DIR            1125
#define USED_BLOCKS_END         1205
#define WIPE_BLOCKS             1250

#define INO_ROOT                2
#define INO_JOURNAL             8
#define INO_FIRST_FREE          35

#define EXT4_SUPER_MAGIC        0xEF53
#define EXT4_EXT_MAGIC          0xF30A
#define EXT4_MODE_DIR           0x41ED
#define EXT4_FT_DIR             2
#define EXT4_EXTENTS_FL         0x00080000U

typedef struct __attribute__((packed)) {
    uint32_t ee_block;
    uint16_t ee_len;
    uint16_t ee_start_hi;
    uint32_t ee_start_lo;
} Ext4Extent;

typedef struct __attribute__((packed)) {
    uint16_t eh_magic;
    uint16_t eh_entries;
    uint16_t eh_max;
    uint16_t eh_depth;
    uint32_t eh_generation;
} Ext4ExtentHdr;

typedef struct __attribute__((packed)) {
    uint32_t s_inodes_count;
    uint32_t s_blocks_count;
    uint32_t s_r_blocks_count;
    uint32_t s_free_blocks_count;
    uint32_t s_free_inodes_count;
    uint32_t s_first_data_block;
    uint32_t s_log_block_size;
    uint32_t s_log_frag_size;
    uint32_t s_blocks_per_group;
    uint32_t s_frags_per_group;
    uint32_t s_inodes_per_group;
    uint32_t s_mtime;
    uint32_t s_wtime;
    uint16_t s_mnt_count;
    uint16_t s_max_mnt_count;
    uint16_t s_magic;
    uint16_t s_state;
    uint16_t s_errors;
    uint16_t s_minor_rev_level;
    uint32_t s_lastcheck;
    uint32_t s_checkinterval;
    uint32_t s_creator_os;
    uint32_t s_rev_level;
    uint16_t s_def_resuid;
    uint16_t s_def_resgid;
    uint32_t s_first_ino;
    uint16_t s_inode_size;
    uint16_t s_block_group_nr;
    uint32_t s_feature_compat;
    uint32_t s_feature_incompat;
    uint32_t s_feature_ro_compat;
    uint8_t  s_uuid[16];
    uint8_t  s_volume_name[16];
    uint8_t  s_last_mounted[64];
    uint32_t s_algorithm_usage_bitmap;
} Ext4SuperBlock;

typedef struct __attribute__((packed)) {
    uint32_t bg_block_bitmap;
    uint32_t bg_inode_bitmap;
    uint32_t bg_inode_table;
    uint16_t bg_free_blocks_count;
    uint16_t bg_free_inodes_count;
    uint16_t bg_used_dirs_count;
    uint16_t bg_flags;
    uint32_t bg_exclude_bitmap;
    uint16_t bg_block_bitmap_csum;
    uint16_t bg_inode_bitmap_csum;
    uint16_t bg_itable_unused;
    uint16_t bg_checksum;
} Ext4GroupDesc;

typedef struct __attribute__((packed)) {
    uint16_t i_mode;
    uint16_t i_uid;
    uint32_t i_size_lo;
    uint32_t i_atime;
    uint32_t i_ctime;
    uint32_t i_mtime;
    uint32_t i_dtime;
    uint16_t i_gid;
    uint16_t i_links_count;
    uint32_t i_blocks_lo;
    uint32_t i_flags;
    uint32_t i_osd1;
    uint8_t  i_block[60];
    uint32_t i_generation;
    uint32_t i_file_acl_lo;
    uint32_t i_size_high;
    uint32_t i_obso_faddr;
    uint16_t i_blocks_high;
    uint16_t i_file_acl_high;
    uint16_t i_uid_high;
    uint16_t i_gid_high;
    uint16_t i_checksum_lo;
    uint16_t i_reserved;
} Ext4Inode;

static const char* blk_svc = 0;

static void memzero(void* p, uint32_t n) {
    uint8_t* b = (uint8_t*)p;
    for (uint32_t i = 0; i < n; i++) b[i] = 0;
}

static void memcopy(void* dst, const void* src, uint32_t n) {
    uint8_t* d = (uint8_t*)dst;
    const uint8_t* s = (const uint8_t*)src;
    for (uint32_t i = 0; i < n; i++) d[i] = s[i];
}

static int blk_read(uint32_t block, uint8_t* buf) {
    uint64_t lba = (uint64_t)block * EXT4_SECTORS_PER_BLOCK;
    if (blk_svc) {
        PxSvcMsg msg;
        memzero(&msg, sizeof(msg));
        msg.op = BLK_OP_READ_SECTORS;
        msg.arg0 = lba;
        msg.arg1 = EXT4_SECTORS_PER_BLOCK;
        msg.out_ptr = (uint64_t)buf;
        msg.out_cap = EXT4_BLOCK_SIZE;
        return sys_svc_call(blk_svc, &msg, 5000) == 0 && msg.out_len == EXT4_BLOCK_SIZE;
    }
    return sys_blk_fallback(0, lba, buf) == 0 && sys_blk_fallback(0, lba + 1, buf + 512) == 0;
}

static int blk_write(uint32_t block, const uint8_t* buf) {
    uint64_t lba = (uint64_t)block * EXT4_SECTORS_PER_BLOCK;
    if (blk_svc) {
        PxSvcMsg msg;
        memzero(&msg, sizeof(msg));
        msg.op = BLK_OP_WRITE_SECTORS;
        msg.arg0 = lba;
        msg.arg1 = EXT4_SECTORS_PER_BLOCK;
        msg.data_ptr = (uint64_t)buf;
        msg.data_len = EXT4_BLOCK_SIZE;
        return sys_svc_call(blk_svc, &msg, 5000) == 0;
    }
    return sys_blk_fallback(1, lba, (void*)buf) == 0 && sys_blk_fallback(1, lba + 1, (void*)(buf + 512)) == 0;
}

static void set_extent(Ext4Inode* in, uint32_t start, uint32_t len) {
    Ext4ExtentHdr hdr = { EXT4_EXT_MAGIC, (uint16_t)(len > 0), 4, 0, 0 };
    memcopy(in->i_block, &hdr, sizeof(hdr));
    if (len > 0) {
        Ext4Extent ext = { 0, (uint16_t)len, 0, start };
        memcopy(in->i_block + sizeof(hdr), &ext, sizeof(ext));
    }
    in->i_flags |= EXT4_EXTENTS_FL;
}

static int write_inode(uint32_t ino, const Ext4Inode* in) {
    uint32_t blk = BLK_INODE_TABLE + (ino - 1) / 4;
    uint32_t off = ((ino - 1) % 4) * EXT4_INODE_SIZE;
    uint8_t buf[EXT4_BLOCK_SIZE];
    if (!blk_read(blk, buf)) return 0;
    memzero(buf + off, EXT4_INODE_SIZE);
    memcopy(buf + off, in, sizeof(Ext4Inode));
    return blk_write(blk, buf);
}

int main(int argc, char** argv) {
    (void)argc; (void)argv;

    if (sys_svc_exists("blk.virtio")) blk_svc = "blk.virtio";
    else if (sys_svc_exists("blk.ide")) blk_svc = "blk.ide";

    printf("[mkfs.ext4] Formatting...\n");

    uint8_t blk[EXT4_BLOCK_SIZE];
    memzero(blk, EXT4_BLOCK_SIZE);
    for (uint32_t b = 0; b < WIPE_BLOCKS; b++) {
        if (!blk_write(b, blk)) {
            printf("[mkfs.ext4] I/O error\n");
            return -1;
        }
    }

    Ext4SuperBlock sb;
    memzero(&sb, sizeof(sb));
    sb.s_inodes_count      = EXT4_INODE_COUNT;
    sb.s_blocks_count      = EXT4_BLOCKS_TOTAL;
    sb.s_free_blocks_count = EXT4_BLOCKS_TOTAL - USED_BLOCKS_END;
    sb.s_free_inodes_count = EXT4_INODE_COUNT - 34;
    sb.s_first_data_block  = 1;
    sb.s_blocks_per_group  = EXT4_BLOCKS_TOTAL;
    sb.s_frags_per_group   = EXT4_BLOCKS_TOTAL;
    sb.s_inodes_per_group  = EXT4_INODE_COUNT;
    sb.s_magic             = EXT4_SUPER_MAGIC;
    sb.s_state             = 1;
    sb.s_errors            = 1;
    sb.s_rev_level         = 1;
    sb.s_first_ino         = INO_FIRST_FREE;
    sb.s_inode_size        = EXT4_INODE_SIZE;
    sb.s_feature_compat    = 0x04;
    sb.s_feature_incompat  = 0x40;

    memzero(blk, EXT4_BLOCK_SIZE);
    memcopy(blk, &sb, sizeof(sb));
    blk_write(BLK_SUPERBLOCK, blk);

    Ext4GroupDesc gd;
    memzero(&gd, sizeof(gd));
    gd.bg_block_bitmap      = BLK_BLOCK_BITMAP;
    gd.bg_inode_bitmap      = BLK_INODE_BITMAP;
    gd.bg_inode_table       = BLK_INODE_TABLE;
    gd.bg_free_blocks_count = (uint16_t)(EXT4_BLOCKS_TOTAL - USED_BLOCKS_END);
    gd.bg_free_inodes_count = (uint16_t)(EXT4_INODE_COUNT - 34);
    gd.bg_used_dirs_count   = 1;

    memzero(blk, EXT4_BLOCK_SIZE);
    memcopy(blk, &gd, sizeof(gd));
    blk_write(BLK_GROUP_DESC, blk);

    memzero(blk, EXT4_BLOCK_SIZE);
    for (uint32_t i = 0; i < USED_BLOCKS_END; i++) blk[i >> 3] |= (uint8_t)(1U << (i & 7));
    blk_write(BLK_BLOCK_BITMAP, blk);

    memzero(blk, EXT4_BLOCK_SIZE);
    for (uint32_t i = 0; i < 34; i++) blk[i >> 3] |= (uint8_t)(1U << (i & 7));
    blk_write(BLK_INODE_BITMAP, blk);

    memzero(blk, EXT4_BLOCK_SIZE);
    uint32_t rino = INO_ROOT;
    uint16_t r1 = 12, r2 = EXT4_BLOCK_SIZE - 12;
    memcopy(blk, &rino, 4);      memcopy(blk + 4, &r1, 2);  blk[6] = 1;  blk[7] = EXT4_FT_DIR;  blk[8] = '.';
    memcopy(blk + 12, &rino, 4); memcopy(blk + 16, &r2, 2); blk[18] = 2; blk[19] = EXT4_FT_DIR; blk[20] = '.'; blk[21] = '.';
    blk_write(BLK_ROOT_DIR, blk);

    Ext4Inode root;
    memzero(&root, sizeof(root));
    root.i_mode = EXT4_MODE_DIR;
    root.i_size_lo = EXT4_BLOCK_SIZE;
    root.i_links_count = 2;
    root.i_blocks_lo = EXT4_SECTORS_PER_BLOCK;
    set_extent(&root, BLK_ROOT_DIR, 1);
    write_inode(INO_ROOT, &root);

    Ext4Inode jrn;
    memzero(&jrn, sizeof(jrn));
    jrn.i_mode = 0x8180;
    jrn.i_size_lo = JOURNAL_BLOCKS * EXT4_BLOCK_SIZE;
    jrn.i_links_count = 1;
    jrn.i_blocks_lo = JOURNAL_BLOCKS * EXT4_SECTORS_PER_BLOCK;
    set_extent(&jrn, BLK_JOURNAL, JOURNAL_BLOCKS);
    write_inode(INO_JOURNAL, &jrn);

    printf("[mkfs.ext4] Done.\n");
    return 0;
}
