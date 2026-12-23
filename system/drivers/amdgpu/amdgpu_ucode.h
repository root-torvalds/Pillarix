#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Форматы заголовков микрокода AMD (совместимы с linux-firmware/amdgpu/ <chip>_<ip>.bin).
 * Все поля хранятся в Little-Endian.
 */

#pragma pack(push, 1)

/* Общий заголовок всех бинарников микрокода AMDGPU (v1.0) */
typedef struct {
    uint32_t size_bytes;                /* Размер всего файла с заголовком */
    uint32_t header_size_bytes;         /* Размер заголовка в байтах */
    uint16_t header_version_major;      /* Старшая версия заголовка */
    uint16_t header_version_minor;      /* Младшая версия заголовка */
    uint16_t ip_version_major;          /* Версия IP-блока (major) */
    uint16_t ip_version_minor;          /* Версия IP-блока (minor) */
    uint32_t ucode_version;             /* Версия микрокода */
    uint32_t ucode_size_bytes;          /* Размер полезной нагрузки ucode */
    uint32_t ucode_array_offset_bytes;  /* Смещение начала ucode от начала файла */
    uint32_t crc32;                     /* CRC32 (если 0 — не проверяется) */
} amdgpu_common_fw_header_t;

/* Заголовок CP/GFX (PFP, ME, CE, MEC) v1.0 */
typedef struct {
    amdgpu_common_fw_header_t header;
    uint32_t jt_offset;                 /* Jump Table offset (в dword) */
    uint32_t jt_size;                   /* Jump Table size (в dword) */
} amdgpu_gfx_fw_header_v1_0_t;

/* Заголовок RLC (RunList Controller) v2.0 */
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

/* Заголовок SDMA (System DMA Engine) v1.0 */
typedef struct {
    amdgpu_common_fw_header_t header;
    uint32_t ucode_feature_version;
    uint32_t jt_offset;
    uint32_t jt_size;
} amdgpu_sdma_fw_header_v1_0_t;

/* Заголовок SMC / SMU (System Management Controller) v1.0 */
typedef struct {
    amdgpu_common_fw_header_t header;
    uint32_t ucode_start_addr;
} amdgpu_smc_fw_header_v1_0_t;

#pragma pack(pop)

/* Типы загружаемых бинарников микрокода */
typedef enum {
    AMDGPU_UCODE_ID_CP_PFP = 0,     /* Command Processor: Pre-Fetch Parser */
    AMDGPU_UCODE_ID_CP_ME,          /* Command Processor: Micro Engine */
    AMDGPU_UCODE_ID_CP_CE,          /* Command Processor: Constant Engine */
    AMDGPU_UCODE_ID_CP_MEC1,        /* Compute Micro Engine 1 */
    AMDGPU_UCODE_ID_RLC,            /* RunList Controller */
    AMDGPU_UCODE_ID_SDMA0,          /* System DMA Engine 0 */
    AMDGPU_UCODE_ID_SMC,            /* System Management Controller (SMU) */
    AMDGPU_UCODE_ID_MAX
} amdgpu_ucode_id_t;

/* Максимальный размер одного файла микрокода при загрузке с ext4 (1 МБ) */
#define AMDGPU_UCODE_MAX_FILE_SIZE  (1024U * 1024U)

/* Дескриптор загруженного микрокода */
typedef struct {
    amdgpu_ucode_id_t id;
    char              path[128];        /* Путь на ext4 (напр. /lib/firmware/amdgpu/polaris10_pfp.bin) */
    void             *raw_alloc;        /* Исходный указатель malloc() для free() */
    uint8_t          *data;             /* 4KB-выровненный буфер всего файла */
    uint64_t          phys_addr;        /* Физический адрес для DMA загрузки в GPU */
    uint32_t          file_size;        /* Фактический размер файла */
    const uint8_t    *ucode_payload;    /* Указатель на payload (data + ucode_array_offset_bytes) */
    uint32_t          ucode_size;       /* Размер полезной нагрузки ucode */
    uint32_t          ucode_version;    /* Версия из заголовка */
    uint16_t          hdr_major;
    uint16_t          hdr_minor;
    int               loaded;           /* 1, если файл успешно загружен и валиден */
} amdgpu_ucode_blob_t;

typedef struct {
    amdgpu_ucode_blob_t blobs[AMDGPU_UCODE_ID_MAX];
    uint32_t            loaded_count;
} amdgpu_ucode_set_t;

#ifdef __cplusplus
}
#endif
