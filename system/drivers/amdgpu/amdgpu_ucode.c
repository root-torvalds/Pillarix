#include "../../kernel/kernel/kernel.h"
#include "amdgpu.h"

extern uint64_t kernel_virtual_to_physical(void *virtual_addr);

/* Внешняя функция чтения файлов с ext4 (Rust FFI) */
extern int ext4_read_file_to_buffer(const char *path, void *buf, uint32_t max_size);

/* Таблица суффиксов файлов микрокода в linux-firmware/amdgpu/ */
typedef struct {
    amdgpu_ucode_id_t id;
    const char       *label;
    const char       *suffix;
} ucode_desc_t;

static const ucode_desc_t g_ucode_descs[AMDGPU_UCODE_ID_MAX] = {
    { AMDGPU_UCODE_ID_CP_PFP,  "CP_PFP",  "_pfp.bin"   },
    { AMDGPU_UCODE_ID_CP_ME,   "CP_ME",   "_me.bin"    },
    { AMDGPU_UCODE_ID_CP_CE,   "CP_CE",   "_ce.bin"    },
    { AMDGPU_UCODE_ID_CP_MEC1, "CP_MEC1", "_mec.bin"   },
    { AMDGPU_UCODE_ID_RLC,     "RLC",     "_rlc.bin"   },
    { AMDGPU_UCODE_ID_SDMA0,   "SDMA0",   "_sdma.bin"  },
    { AMDGPU_UCODE_ID_SMC,     "SMC",     "_smc.bin"   }
};

/* Локальная сборка пути без libc sprintf */
static void build_fw_path(char *out, size_t out_cap, const char *dir, const char *prefix, const char *suffix) {
    size_t pos = 0;
    const char *parts[3] = { dir, prefix, suffix };
    for (int p = 0; p < 3; p++) {
        const char *s = parts[p];
        if (!s) continue;
        while (*s && pos + 1 < out_cap) {
            out[pos++] = *s++;
        }
    }
    if (out_cap > 0) out[pos] = '\0';
}

/* Проверка корректности common_firmware_header */
static int validate_common_header(amdgpu_ucode_blob_t *blob) {
    if (!blob || !blob->data || blob->file_size < sizeof(amdgpu_common_fw_header_t)) {
        return -1;
    }

    const amdgpu_common_fw_header_t *hdr = (const amdgpu_common_fw_header_t *)blob->data;

    if (hdr->header_size_bytes == 0 || hdr->header_size_bytes > blob->file_size) {
        return -2;
    }
    if (hdr->ucode_array_offset_bytes > blob->file_size) {
        return -3;
    }
    if (hdr->ucode_size_bytes > blob->file_size - hdr->ucode_array_offset_bytes) {
        return -4;
    }
    if (hdr->size_bytes != 0 && hdr->size_bytes > blob->file_size) {
        return -5;
    }

    blob->hdr_major     = hdr->header_version_major;
    blob->hdr_minor     = hdr->header_version_minor;
    blob->ucode_version = hdr->ucode_version;
    blob->ucode_size    = hdr->ucode_size_bytes;
    blob->ucode_payload = blob->data + hdr->ucode_array_offset_bytes;
    return 0;
}

static int load_single_ucode(const char *fw_prefix, const ucode_desc_t *desc, amdgpu_ucode_blob_t *blob) {
    memset(blob, 0, sizeof(*blob));
    blob->id = desc->id;

    /* Сначала ищем в /lib/firmware/amdgpu/, затем запасной путь /firmware/amdgpu/ */
    static const char *const search_dirs[] = {
        "/lib/firmware/amdgpu/",
        "/firmware/amdgpu/"
    };

    void *raw = malloc((unsigned long)AMDGPU_UCODE_MAX_FILE_SIZE + 4096UL);
    if (!raw) {
        amdgpu_log_str("[AMDGPU] FW: out of kernel heap for ");
        amdgpu_log_str(desc->label);
        amdgpu_log_str("\r\n");
        return -1;
    }

    uint64_t aligned = ((uint64_t)(uintptr_t)raw + 4095ULL) & ~4095ULL;
    uint8_t *buf = (uint8_t *)(uintptr_t)aligned;

    int bytes_read = -1;
    for (size_t d = 0; d < sizeof(search_dirs) / sizeof(search_dirs[0]); d++) {
        build_fw_path(blob->path, sizeof(blob->path), search_dirs[d], fw_prefix, desc->suffix);
        bytes_read = ext4_read_file_to_buffer(blob->path, buf, AMDGPU_UCODE_MAX_FILE_SIZE);
        if (bytes_read > 0) {
            break;
        }
    }

    if (bytes_read <= 0) {
        free(raw);
        blob->path[0] = '\0';
        amdgpu_log_str("[AMDGPU] FW: missing ");
        amdgpu_log_str(desc->label);
        amdgpu_log_str(" (expected ");
        amdgpu_log_str(fw_prefix);
        amdgpu_log_str(desc->suffix);
        amdgpu_log_str(")\r\n");
        return -1;
    }

    blob->raw_alloc = raw;
    blob->data      = buf;
    blob->file_size = (uint32_t)bytes_read;
    blob->phys_addr = kernel_virtual_to_physical(buf);
    if (blob->phys_addr == 0) {
        blob->phys_addr = (uint64_t)(uintptr_t)buf;
    }

    /* Уменьшаем выделенный кусок? Оставляем raw_alloc до освобождения (безопасно для выровненного буфера). */
    int vrc = validate_common_header(blob);
    if (vrc != 0) {
        amdgpu_log_str("[AMDGPU] FW: invalid header for ");
        amdgpu_log_str(blob->path);
        amdgpu_log_str(" (err=");
        amdgpu_log_dec((uint64_t)(uint32_t)(-vrc));
        amdgpu_log_str(")\r\n");
        free(raw);
        memset(blob, 0, sizeof(*blob));
        blob->id = desc->id;
        return -2;
    }

    blob->loaded = 1;
    amdgpu_log_str("[AMDGPU] FW: loaded ");
    amdgpu_log_str(desc->label);
    amdgpu_log_str(" <- ");
    amdgpu_log_str(blob->path);
    amdgpu_log_str(" (size=");
    amdgpu_log_dec(blob->file_size);
    amdgpu_log_str(", ucode_ver=");
    amdgpu_log_hex(blob->ucode_version);
    amdgpu_log_str(", hdr=");
    amdgpu_log_dec(blob->hdr_major);
    amdgpu_log_str(".");
    amdgpu_log_dec(blob->hdr_minor);
    amdgpu_log_str(")\r\n");
    return 0;
}

int amdgpu_ucode_load_all(amdgpu_device_t *adev) {
    if (!adev || !adev->present) return -1;
    if (!adev->fw_prefix || adev->family == AMDGPU_FAMILY_UNKNOWN) {
        amdgpu_log_str("[AMDGPU] FW: unknown chip prefix, skipping firmware load.\r\n");
        return -1;
    }

    adev->ucode.loaded_count = 0;

    for (int i = 0; i < AMDGPU_UCODE_ID_MAX; i++) {
        if (load_single_ucode(adev->fw_prefix, &g_ucode_descs[i], &adev->ucode.blobs[i]) == 0) {
            adev->ucode.loaded_count++;
        }
    }

    amdgpu_log_str("[AMDGPU] FW: loaded ");
    amdgpu_log_dec(adev->ucode.loaded_count);
    amdgpu_log_str("/");
    amdgpu_log_dec(AMDGPU_UCODE_ID_MAX);
    amdgpu_log_str(" firmware images.\r\n");

    return (adev->ucode.loaded_count > 0) ? 0 : -1;
}

void amdgpu_ucode_release_all(amdgpu_device_t *adev) {
    if (!adev) return;
    for (int i = 0; i < AMDGPU_UCODE_ID_MAX; i++) {
        if (adev->ucode.blobs[i].raw_alloc) {
            free(adev->ucode.blobs[i].raw_alloc);
        }
        memset(&adev->ucode.blobs[i], 0, sizeof(adev->ucode.blobs[i]));
        adev->ucode.blobs[i].id = (amdgpu_ucode_id_t)i;
    }
    adev->ucode.loaded_count = 0;
}

int amdgpu_ucode_is_ready(const amdgpu_device_t *adev) {
    if (!adev) return 0;
    return (adev->ucode.blobs[AMDGPU_UCODE_ID_CP_PFP].loaded &&
            adev->ucode.blobs[AMDGPU_UCODE_ID_CP_ME].loaded &&
            adev->ucode.blobs[AMDGPU_UCODE_ID_RLC].loaded &&
            adev->ucode.blobs[AMDGPU_UCODE_ID_SDMA0].loaded) ? 1 : 0;
}
