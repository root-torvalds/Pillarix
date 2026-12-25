#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* AMD firmware headers (LE, linux-firmware layout) */

#pragma pack(push, 1)

typedef struct {
    uint32_t size_bytes;
    uint32_t header_size_bytes;
    uint16_t header_version_major;
    uint16_t header_version_minor;
    uint16_t ip_version_major;
    uint16_t ip_version_minor;
    uint32_t ucode_version;
    uint32_t ucode_size_bytes;
    uint32_t ucode_array_offset_bytes;
    uint32_t crc32;                     /* 0 = unchecked */
} amdgpu_common_fw_header_t;

typedef struct {
    amdgpu_common_fw_header_t header;
    uint32_t jt_offset;                 /* dwords */
    uint32_t jt_size;                   /* dwords */
} amdgpu_gfx_fw_header_v1_0_t;

typedef struct {
    amdgpu_common_fw_header_t header;
    uint32_t rlc_feature_version;
    uint32_t save_and_restore_offset;
    uint32_t clear_state_descriptor_offset;
    uint32_t avail_scratch_ram_locations;
    uint32_t reg_restore_list_size;
    uint32_t reg_list_format_start;
    uint32_t reg_list_format_separate_start;
    uint32_t starting_offsets_start;
    uint32_t reg_list_format_size_bytes;
    uint32_t reg_list_size_bytes;
    uint32_t register_list_format_offset_bytes;
    uint32_t register_list_offset_bytes;
} amdgpu_rlc_fw_header_v2_0_t;

typedef struct {
    amdgpu_common_fw_header_t header;
    uint32_t ucode_feature_version;
    uint32_t jt_offset;
    uint32_t jt_size;
} amdgpu_sdma_fw_header_v1_0_t;

typedef struct {
    amdgpu_common_fw_header_t header;
    uint32_t ucode_start_addr;
} amdgpu_smc_fw_header_v1_0_t;

#pragma pack(pop)

typedef enum {
    AMDGPU_UCODE_ID_CP_PFP = 0,
    AMDGPU_UCODE_ID_CP_ME,
    AMDGPU_UCODE_ID_CP_CE,
    AMDGPU_UCODE_ID_CP_MEC1,
    AMDGPU_UCODE_ID_RLC,
    AMDGPU_UCODE_ID_SDMA0,
    AMDGPU_UCODE_ID_SMC,
    AMDGPU_UCODE_ID_MAX
} amdgpu_ucode_id_t;

/* 1M */
#define AMDGPU_UCODE_MAX_FILE_SIZE  (1024U * 1024U)

typedef struct {
    amdgpu_ucode_id_t id;
    char              path[128];
    void             *raw_alloc;
    uint8_t          *data;
    uint64_t          phys_addr;
    uint32_t          file_size;
    const uint8_t    *ucode_payload;
    uint32_t          ucode_size;
    uint32_t          ucode_version;
    uint16_t          hdr_major;
    uint16_t          hdr_minor;
    int               loaded;
} amdgpu_ucode_blob_t;

typedef struct {
    amdgpu_ucode_blob_t blobs[AMDGPU_UCODE_ID_MAX];
    uint32_t            loaded_count;
} amdgpu_ucode_set_t;

#ifdef __cplusplus
}
#endif
