#include "../efi.h"

void __attribute__((ms_abi)) kernel_main(BootInfo* info);
void init_heap(void* free_ram_start, unsigned long free_ram_size);
typedef void (__attribute__((ms_abi)) *kernel_entry_t)(BootInfo*);

static const EFI_GUID gop_guid = {0x9042a9de, 0x23dc, 0x4a38, {0x96, 0xfb, 0x7a, 0xde, 0xd0, 0x80, 0x51, 0x6a}};

EFIAPI EFI_GRAPHICS_OUTPUT_PROTOCOL* init_gop(EFI_SYSTEM_TABLE *SystemTable) {
    if (!SystemTable || !SystemTable->BootServices) return 0;
    EFI_BOOT_SERVICES *bs = SystemTable->BootServices;
    EFI_GRAPHICS_OUTPUT_PROTOCOL *gop = 0;

    long long status = bs->LocateProtocol((EFI_GUID*)&gop_guid, 0, (void**)&gop);
    if (status != 0 || !gop || !gop->Mode) return 0;

    UINT32 best_mode = 0xFFFFFFFF;
    for (UINT32 i = 0; i < gop->Mode->MaxMode; i++) {
        UINTN size_of_info = 0;
        EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *info = 0;
        status = gop->QueryMode(gop, i, &size_of_info, &info);
        if (status == 0 && info) {
            // Запрашиваем 1920x1080
            if (info->HorizontalResolution == 1920 && info->VerticalResolution == 1080 &&
                (info->PixelFormat == 0 || info->PixelFormat == 1)) {
                if (gop->SetMode(gop, i) == 0) {
                    if (gop->Mode->FrameBufferBase != 0) {
                        best_mode = i;
                        break;
                    }
                }
            }
        }
    }

    if (best_mode == 0xFFFFFFFF) {
        for (UINT32 i = 0; i < gop->Mode->MaxMode; i++) {
            if (gop->SetMode(gop, i) == 0) {
                if (gop->Mode->FrameBufferBase != 0 && gop->Mode->Info &&
                    (gop->Mode->Info->PixelFormat == 0 || gop->Mode->Info->PixelFormat == 1)) {
                    best_mode = i;
                    break;
                }
            }
        }
    }

    if (best_mode == 0xFFFFFFFF) return 0;
    gop->SetMode(gop, best_mode);
    return gop;
}

EFIAPI long long efi_main(EFI_HANDLE ImageHandle, EFI_SYSTEM_TABLE *SystemTable) {
    EFI_BOOT_SERVICES *bs = SystemTable->BootServices;

    EFI_GRAPHICS_OUTPUT_PROTOCOL *gop = init_gop(SystemTable);
    if (!gop) {
        while(1) { __asm__ __volatile__("hlt"); }
    }

    unsigned long long v_buffer_addr = 0;
    // 1920 * 1080 * 4 / 4096 = 2025 страниц
    long long status = bs->AllocatePages(0, 4, 2025, &v_buffer_addr);
    if (status != 0) {
        while(1) { __asm__ __volatile__("hlt"); }
    }

    // Выделяем кучу ядра через UEFI (от 128 МБ вниз до 16 МБ)
    unsigned long long heap_addr = 0;
    unsigned long heap_pages = 131072; // 128 МБ
    while (heap_pages >= 4096) {
        if (bs->AllocatePages(0, 2, heap_pages, &heap_addr) == 0 && heap_addr != 0) {
            break;
        }
        heap_pages -= 4096;
    }

    BootInfo info;
    info.FrameBufferBase = (void*)gop->Mode->FrameBufferBase;
    info.FrameBufferSize = gop->Mode->FrameBufferSize;
    info.HorizontalResolution = gop->Mode->Info ? gop->Mode->Info->HorizontalResolution : 1920;
    info.VerticalResolution = gop->Mode->Info ? gop->Mode->Info->VerticalResolution : 1080;
    info.PixelsPerScanLine = (gop->Mode->Info) ? gop->Mode->Info->PixelsPerScanLine : 1920;
    info.VirtualFrameBuffer = (void*)v_buffer_addr;
    info.SystemTable = (void*)SystemTable;

    UINTN map_size = 0;
    UINTN map_key = 0;
    UINTN desc_size = 0;
    UINT32 desc_ver = 0;

    bs->GetMemoryMap(&map_size, 0, &map_key, &desc_size, &desc_ver);
    map_size += 2048;

    unsigned long long map_buffer = 0;
    bs->AllocatePages(0, 4, (map_size / 4096) + 1, &map_buffer);

    status = bs->GetMemoryMap(&map_size, (void*)map_buffer, &map_key, &desc_size, &desc_ver);
    if (status != 0) {
        while(1) { __asm__ __volatile__("hlt"); }
    }

    status = bs->ExitBootServices(ImageHandle, map_key);
    if (status != 0) {
        bs->GetMemoryMap(&map_size, (void*)map_buffer, &map_key, &desc_size, &desc_ver);
        bs->ExitBootServices(ImageHandle, map_key);
    }

    if (heap_addr != 0) {
        init_heap((void*)heap_addr, heap_pages * 4096UL);
    }

    kernel_entry_t start_kernel = (kernel_entry_t)kernel_main;
    start_kernel(&info);

    while (1) {
        __asm__ __volatile__("hlt");
    }
    return 0;
}
