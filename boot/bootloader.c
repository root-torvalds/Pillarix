#include "../efi.h"

#define EFI_PAGE_SIZE          4096ULL
#define EFI_ALLOCATE_ANY_PAGES 0
#define EFI_LOADER_DATA        2
#define EFI_BOOT_SERVICES_DATA 4

#define EFI_PIXEL_RGBX_8BIT    0
#define EFI_PIXEL_BGRX_8BIT    1

#define TARGET_RES_X           1920U
#define TARGET_RES_Y           1080U
#define HEAP_MAX_PAGES         131072UL /* 512 МиБ */
#define HEAP_MIN_PAGES         4096UL
#define HEAP_STEP_PAGES        4096UL
#define MMAP_SLACK_BYTES       2048U

typedef void (__attribute__((ms_abi)) *kernel_entry_t)(BootInfo *);

void __attribute__((ms_abi)) kernel_main(BootInfo *info);
void init_heap(void *free_ram_start, unsigned long free_ram_size);

static const EFI_GUID gop_guid = {
    0x9042a9de, 0x23dc, 0x4a38,
    { 0x96, 0xfb, 0x7a, 0xde, 0xd0, 0x80, 0x51, 0x6a }
};

static inline void halt_forever(void) {
    for (;;) {
        __asm__ __volatile__("hlt");
    }
}

static inline int is_supported_pixel_format(int fmt) {
    return fmt == EFI_PIXEL_RGBX_8BIT || fmt == EFI_PIXEL_BGRX_8BIT;
}

static EFI_GRAPHICS_OUTPUT_PROTOCOL *init_gop(EFI_SYSTEM_TABLE *sys_table) {
    if (!sys_table || !sys_table->BootServices) {
        return 0;
    }

    EFI_BOOT_SERVICES *bs = sys_table->BootServices;
    EFI_GRAPHICS_OUTPUT_PROTOCOL *gop = 0;

    if (bs->LocateProtocol((EFI_GUID *)&gop_guid, 0, (void **)&gop) != 0 ||
        !gop || !gop->Mode) {
        return 0;
    }

    UINT32 best_mode = 0xFFFFFFFFU;
    UINT32 fallback_mode = 0xFFFFFFFFU;

    for (UINT32 i = 0; i < gop->Mode->MaxMode; i++) {
        UINTN info_size = 0;
        EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *mode_info = 0;
        if (gop->QueryMode(gop, i, &info_size, &mode_info) != 0 || !mode_info) {
            continue;
        }
        if (!is_supported_pixel_format(mode_info->PixelFormat)) {
            continue;
        }
        if (fallback_mode == 0xFFFFFFFFU) {
            fallback_mode = i;
        }
        if (mode_info->HorizontalResolution == TARGET_RES_X &&
            mode_info->VerticalResolution == TARGET_RES_Y) {
            best_mode = i;
            break;
        }
    }

    UINT32 chosen = (best_mode != 0xFFFFFFFFU) ? best_mode : fallback_mode;
    if (chosen == 0xFFFFFFFFU) {
        return 0;
    }
    if (gop->SetMode(gop, chosen) != 0 || gop->Mode->FrameBufferBase == 0) {
        return 0;
    }
    return gop;
}

EFIAPI long long efi_main(EFI_HANDLE image_handle, EFI_SYSTEM_TABLE *sys_table) {
    if (!sys_table || !sys_table->BootServices) {
        halt_forever();
    }

    EFI_BOOT_SERVICES *bs = sys_table->BootServices;
    EFI_GRAPHICS_OUTPUT_PROTOCOL *gop = init_gop(sys_table);
    if (!gop) {
        halt_forever();
    }

    UINT32 res_x = gop->Mode->Info ? gop->Mode->Info->HorizontalResolution : TARGET_RES_X;
    UINT32 res_y = gop->Mode->Info ? gop->Mode->Info->VerticalResolution : TARGET_RES_Y;
    UINT32 stride = gop->Mode->Info ? gop->Mode->Info->PixelsPerScanLine : res_x;

    UINTN vbuf_bytes = (UINTN)res_x * (UINTN)res_y * 4ULL;
    UINTN vbuf_pages = (vbuf_bytes + EFI_PAGE_SIZE - 1ULL) / EFI_PAGE_SIZE;
    unsigned long long vbuf_addr = 0;

    if (bs->AllocatePages(EFI_ALLOCATE_ANY_PAGES, EFI_BOOT_SERVICES_DATA,
                          vbuf_pages, &vbuf_addr) != 0 || vbuf_addr == 0) {
        halt_forever();
    }

    /* Ищем сверху вниз наибольший непрерывный блок памяти, который может выдать UEFI. */
    unsigned long long heap_addr = 0;
    unsigned long heap_pages = HEAP_MAX_PAGES;
    while (heap_pages >= HEAP_MIN_PAGES) {
        if (bs->AllocatePages(EFI_ALLOCATE_ANY_PAGES, EFI_LOADER_DATA,
                              heap_pages, &heap_addr) == 0 && heap_addr != 0) {
            break;
        }
        heap_pages -= HEAP_STEP_PAGES;
    }

    BootInfo info = {
        .FrameBufferBase = (void *)gop->Mode->FrameBufferBase,
        .FrameBufferSize = gop->Mode->FrameBufferSize,
        .HorizontalResolution = res_x,
        .VerticalResolution = res_y,
        .PixelsPerScanLine = stride,
        .VirtualFrameBuffer = (void *)vbuf_addr,
        .SystemTable = (void *)sys_table,
    };

    UINTN map_size = 0;
    UINTN map_key = 0;
    UINTN desc_size = 0;
    UINT32 desc_ver = 0;

    bs->GetMemoryMap(&map_size, 0, &map_key, &desc_size, &desc_ver);
    map_size += MMAP_SLACK_BYTES;

    UINTN map_pages = (map_size + EFI_PAGE_SIZE - 1ULL) / EFI_PAGE_SIZE;
    unsigned long long map_buffer = 0;
    if (bs->AllocatePages(EFI_ALLOCATE_ANY_PAGES, EFI_BOOT_SERVICES_DATA,
                          map_pages, &map_buffer) != 0 || map_buffer == 0) {
        halt_forever();
    }

    if (bs->GetMemoryMap(&map_size, (void *)map_buffer, &map_key, &desc_size, &desc_ver) != 0) {
        halt_forever();
    }

    if (bs->ExitBootServices(image_handle, map_key) != 0) {
        /* Прошивка может обновить карту памяти во время GetMemoryMap; обновляем ключ один раз. */
        map_size = map_pages * EFI_PAGE_SIZE;
        if (bs->GetMemoryMap(&map_size, (void *)map_buffer, &map_key, &desc_size, &desc_ver) != 0 ||
            bs->ExitBootServices(image_handle, map_key) != 0) {
            halt_forever();
        }
    }

    if (heap_addr != 0) {
        init_heap((void *)heap_addr, heap_pages * (unsigned long)EFI_PAGE_SIZE);
    }

    kernel_entry_t start_kernel = (kernel_entry_t)kernel_main;
    start_kernel(&info);

    halt_forever();
    return 0;
}
