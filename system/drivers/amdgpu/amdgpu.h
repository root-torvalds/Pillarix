#pragma once

#include <stdint.h>
#include <stddef.h>
#include "amdgpu_ucode.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Vendor ID AMD/ATI */
#define PCI_VENDOR_ID_AMD           0x1002U

/* Смещения PCI Configuration Space */
#define PCI_REG_VENDOR_ID           0x00U
#define PCI_REG_DEVICE_ID           0x02U
#define PCI_REG_COMMAND             0x04U
#define PCI_REG_STATUS              0x06U
#define PCI_REG_REVISION_ID         0x08U
#define PCI_REG_CLASS_CODE          0x09U
#define PCI_REG_HEADER_TYPE         0x0EU
#define PCI_REG_BAR0                0x10U
#define PCI_REG_BAR1                0x14U
#define PCI_REG_BAR2                0x18U
#define PCI_REG_BAR3                0x1CU
#define PCI_REG_BAR4                0x20U
#define PCI_REG_BAR5                0x24U
#define PCI_REG_SUBSYS_VENDOR_ID    0x2CU
#define PCI_REG_SUBSYS_ID           0x2EU
#define PCI_REG_CAP_PTR             0x34U
#define PCI_REG_INTERRUPT_LINE      0x3CU

/* Биты PCI Command Register */
#define PCI_CMD_IO_SPACE            (1U << 0)
#define PCI_CMD_MEM_SPACE           (1U << 1)
#define PCI_CMD_BUS_MASTER          (1U << 2)
#define PCI_CMD_INTX_DISABLE        (1U << 10)

/* Классы PCI Display Controller */
#define PCI_CLASS_DISPLAY           0x03U

/* Индексы BAR в структуре */
#define AMDGPU_BAR_VRAM             0   /* BAR0: Linear Framebuffer / VRAM */
#define AMDGPU_BAR_DOORBELL         2   /* BAR2: Doorbell aperture */
#define AMDGPU_BAR_IO               4   /* BAR4: Legacy I/O (если есть) */
#define AMDGPU_BAR_MMIO             5   /* BAR5: MMIO регистры (RREG32/WREG32) */

/* Базовые регистры непрямого доступа PCIE (совпадают для GCN/RDNA) */
#define AMDGPU_MM_INDEX             0x0000U
#define AMDGPU_MM_DATA              0x0001U
#define AMDGPU_MM_INDEX_HI          0x0006U

/* Базовые регистры GC/MC (примерные смещения для диагностики) */
#define AMDGPU_MM_CONFIG_MEMSIZE    0x150AU /* GCN/SI/CIK/VI: CONFIG_MEMSIZE (MB) */
#define AMDGPU_MM_RCC_CONFIG_MEMSIZE 0x0DE3U /* Vega/RDNA (NBIO/GC): RCC_CONFIG_MEMSIZE (MB) */

/* Семейства архитектуры AMD GPU */
typedef enum {
    AMDGPU_FAMILY_UNKNOWN = 0,
    AMDGPU_FAMILY_SI,      /* Southern Islands (GCN 1.0: Pitcairn/Tahiti/Cape Verde) */
    AMDGPU_FAMILY_CIK,     /* Sea Islands (GCN 2.0: Bonaire/Hawaii/Kaveri) */
    AMDGPU_FAMILY_VI,      /* Volcanic Islands (GCN 3.0/4.0: Tonga/Fiji/Polaris) */
    AMDGPU_FAMILY_AI,      /* Arctic Islands / Vega (GCN 5.0) */
    AMDGPU_FAMILY_NV,      /* Navi / RDNA 1, 2, 3 */
    AMDGPU_FAMILY_GC_12    /* RDNA 4 / GC 12 */
} amdgpu_family_t;

/* Параметры PCI BAR */
typedef struct {
    uint64_t phys_addr;     /* Физический адрес из BAR */
    uint64_t size;          /* Размер окна в байтах */
    volatile void *virt;    /* Отображённый виртуальный адрес ядра */
    int      is_64bit;      /* 1, если 64-битный BAR */
    int      is_prefetch;   /* 1, если prefetchable */
    int      is_io;         /* 1, если I/O space */
    int      mapped;        /* 1, если успешно смаплен */
} amdgpu_bar_t;

/* Таблица идентификации чипов */
typedef struct {
    uint16_t        device_id;
    amdgpu_family_t family;
    const char     *name;       /* Человекочитаемое имя (напр. "Polaris 10") */
    const char     *fw_prefix;  /* Префикс файлов в linux-firmware (напр. "polaris10") */
} amdgpu_chip_info_t;

/* ---- GPU Memory / VRAM / GART / GPUVM ---- */

#define AMDGPU_PAGE_SIZE        4096ULL
#define AMDGPU_PAGE_SHIFT       12U
#define AMDGPU_VRAM_BLOCK_SIZE  (64ULL * 1024ULL)   /* Гранулярность аллокатора VRAM: 64 КБ */
#define AMDGPU_VRAM_MAX_BLOCKS  65536U              /* До 4 ГБ управляемой VRAM (65536 * 64КБ) */
#define AMDGPU_GART_DEFAULT_SIZE (64ULL * 1024ULL * 1024ULL) /* 64 МБ окно GART */

/* Флаги PTE для таблиц страниц AMD GPUVM / GART */
#define AMDGPU_PTE_VALID        (1ULL << 0)
#define AMDGPU_PTE_SYSTEM       (1ULL << 1)   /* Системная память (GTT/DMA), иначе VRAM */
#define AMDGPU_PTE_SNOOPED      (1ULL << 2)   /* Кэш-когерентность PCIe snoop */
#define AMDGPU_PTE_TMZ          (1ULL << 4)   /* Trusted Memory Zone */
#define AMDGPU_PTE_EXECUTABLE   (1ULL << 4)   /* В новых IP (Vega/RDNA) — бит X */
#define AMDGPU_PTE_READABLE     (1ULL << 5)
#define AMDGPU_PTE_WRITEABLE    (1ULL << 6)
#define AMDGPU_PTE_FRAG(x)      (((uint64_t)(x) & 0x1FULL) << 7)
#define AMDGPU_PTE_PRT          (1ULL << 51)
#define AMDGPU_PTE_ADDR_MASK    0x0000FFFFFFFFF000ULL

/* Флаги PDE для директорий страниц GPUVM */
#define AMDGPU_PDE_VALID        (1ULL << 0)
#define AMDGPU_PDE_BFS(x)       (((uint64_t)(x) & 0x1FULL) << 59) /* Block Fragment Size */
#define AMDGPU_PDE_IS_PTE       (1ULL << 54)  /* Huge page (2MB PDE -> PTE) */

/* Биты доменов памяти */
#define AMDGPU_GEM_DOMAIN_VRAM  (1U << 0)
#define AMDGPU_GEM_DOMAIN_GTT   (1U << 1)

/* Выделенный буфер (Buffer Object) в VRAM */
typedef struct {
    uint64_t offset;        /* Смещение от начала VRAM (BAR0) */
    uint64_t gpu_addr;      /* Виртуальный/MC адрес GPU */
    uint64_t size;          /* Выровненный размер в байтах */
    void    *cpu_addr;      /* Адрес в CPU VA (если BAR0 смаплен) */
    uint32_t domain;        /* AMDGPU_GEM_DOMAIN_* */
    int      valid;
} amdgpu_bo_t;

/* Bitmap-аллокатор VRAM */
typedef struct {
    uint64_t base_phys;                             /* Физический адрес начала VRAM (BAR0) */
    uint64_t total_size;                            /* Общий объём доступной VRAM */
    uint64_t managed_size;                          /* Управляемый объём (<= MAX_BLOCKS * 64KB) */
    uint32_t total_blocks;                          /* Кол-во блоков по 64КБ */
    uint32_t used_blocks;                           /* Кол-во занятых блоков */
    uint32_t next_hint;                             /* Подсказка для next-fit */
    uint8_t  bitmap[AMDGPU_VRAM_MAX_BLOCKS / 8];    /* 8 КБ битмап */
} amdgpu_vram_alloc_t;

/* GART (Graphics Address Remapping Table) — плоская таблица 4КБ страниц для DMA */
typedef struct {
    uint64_t    table_size;     /* Размер окна GART в байтах */
    uint32_t    num_gpu_pages;  /* Кол-во записей PTE */
    uint64_t    gpu_mc_base;    /* Базовый GPU MC адрес окна GART */
    uint64_t   *cpu_table;      /* Виртуальный адрес таблицы PTE (CPU) */
    uint64_t    phys_table;     /* Физический адрес таблицы PTE (DMA) */
    amdgpu_bo_t table_bo;       /* Резерв в VRAM под копию таблицы (если используется) */
    int         ready;
} amdgpu_gart_t;

/* GPUVM — двухуровневая таблица страниц (PDB -> PTB -> 4KB PTE) для контекста процесса/ядра */
#define AMDGPU_VM_PTB_ENTRIES   512U    /* 512 * 8B = 4KB (покрывает 2 МБ на PTB) */
#define AMDGPU_VM_MAX_PTBS      512U    /* 512 * 2MB = 1 ГБ виртуального адресного пространства */

typedef struct {
    uint64_t   *pdb_cpu;                        /* Page Directory Base (CPU VA) */
    uint64_t    pdb_phys;                       /* Page Directory Base (PA / MC) */
    uint64_t   *ptb_cpu[AMDGPU_VM_MAX_PTBS];    /* Таблицы второго уровня (CPU VA) */
    uint64_t    ptb_phys[AMDGPU_VM_MAX_PTBS];   /* Таблицы второго уровня (PA) */
    uint64_t    va_base;                        /* Начало VM-пространства */
    uint64_t    va_size;                        /* Размер VM-пространства (байт) */
    uint32_t    mapped_pages;                   /* Статистика: число отображённых 4КБ страниц */
    int         ready;
} amdgpu_vm_t;

/* Главное состояние устройства AMDGPU KMD */
typedef struct {
    int                 present;        /* 1, если AMD GPU найден на шине PCIe */
    int                 initialized;    /* 1, если Этап 0 завершён без критических ошибок */

    /* PCIe идентификация */
    uint8_t             bus;
    uint8_t             slot;
    uint8_t             func;
    uint16_t            vendor_id;
    uint16_t            device_id;
    uint16_t            subsys_vendor_id;
    uint16_t            subsys_id;
    uint8_t             revision_id;
    uint8_t             irq_line;
    amdgpu_family_t     family;
    const char         *chip_name;
    const char         *fw_prefix;

    /* BARs */
    amdgpu_bar_t        bars[6];
    volatile uint32_t  *mmio;           /* Удобный указатель на BAR5 */
    uint64_t            mmio_size;
    volatile uint32_t  *doorbell;       /* Удобный указатель на BAR2 */
    uint64_t            doorbell_size;
    uint64_t            vram_phys;      /* Физический адрес BAR0 */
    uint64_t            vram_aper_size; /* Размер видимой апертуры BAR0 */
    uint64_t            vram_real_size; /* Полный размер VRAM (в байтах) */
    uint64_t            vram_mc_base;   /* Базовый MC адрес VRAM (обычно 0x000000F400000000 или 0) */

    /* Микрокод (Firmware) */
    amdgpu_ucode_set_t  ucode;

    /* Подсистема памяти */
    amdgpu_vram_alloc_t vram;
    amdgpu_gart_t       gart;
    amdgpu_vm_t         kernel_vm;
} amdgpu_device_t;

/* ---- Логирование в COM1 (0x3F8) ---- */
void amdgpu_log_str(const char *s);
void amdgpu_log_hex(uint64_t val);
void amdgpu_log_dec(uint64_t val);
void amdgpu_log_kv_hex(const char *key, uint64_t val);
void amdgpu_log_kv_str(const char *key, const char *val);

/* ---- Подсистема PCIe и BARs (amdgpu_pci.c) ---- */
int      amdgpu_pci_probe(amdgpu_device_t *adev);
int      amdgpu_pci_map_bars(amdgpu_device_t *adev);
uint32_t amdgpu_rreg32(const amdgpu_device_t *adev, uint32_t reg_idx);
void     amdgpu_wreg32(const amdgpu_device_t *adev, uint32_t reg_idx, uint32_t val);
uint32_t amdgpu_rreg32_pcie(const amdgpu_device_t *adev, uint32_t reg_addr);
void     amdgpu_wreg32_pcie(const amdgpu_device_t *adev, uint32_t reg_addr, uint32_t val);
void     amdgpu_doorbell_write(const amdgpu_device_t *adev, uint32_t dw_offset, uint32_t val);
const amdgpu_chip_info_t *amdgpu_lookup_chip(uint16_t device_id);

/* ---- Подсистема Firmware (amdgpu_ucode.c) ---- */
int  amdgpu_ucode_load_all(amdgpu_device_t *adev);
void amdgpu_ucode_release_all(amdgpu_device_t *adev);
int  amdgpu_ucode_is_ready(const amdgpu_device_t *adev);

/* ---- Подсистема VRAM / GART / GPUVM (amdgpu_mm.c) ---- */
int  amdgpu_vram_init(amdgpu_device_t *adev);
int  amdgpu_vram_alloc(amdgpu_device_t *adev, uint64_t size, uint64_t align, amdgpu_bo_t *out_bo);
void amdgpu_vram_free(amdgpu_device_t *adev, amdgpu_bo_t *bo);
void amdgpu_vram_get_stats(const amdgpu_device_t *adev, uint64_t *total_bytes, uint64_t *used_bytes, uint64_t *free_bytes);

int  amdgpu_gart_init(amdgpu_device_t *adev, uint64_t gart_size);
int  amdgpu_gart_bind(amdgpu_device_t *adev, uint64_t gart_offset, uint64_t sys_phys, uint64_t size, uint64_t flags);
int  amdgpu_gart_unbind(amdgpu_device_t *adev, uint64_t gart_offset, uint64_t size);

int  amdgpu_vm_init(amdgpu_device_t *adev, amdgpu_vm_t *vm, uint64_t va_base, uint64_t va_size);
int  amdgpu_vm_map_page(amdgpu_vm_t *vm, uint64_t gpu_va, uint64_t phys_addr, uint64_t flags);
int  amdgpu_vm_map_range(amdgpu_vm_t *vm, uint64_t gpu_va, uint64_t phys_addr, uint64_t size, uint64_t flags);
int  amdgpu_vm_unmap_range(amdgpu_vm_t *vm, uint64_t gpu_va, uint64_t size);
uint64_t amdgpu_vm_translate(const amdgpu_vm_t *vm, uint64_t gpu_va);
void amdgpu_vm_destroy(amdgpu_vm_t *vm);

/* ---- Главная точка входа Этапа 0 (amdgpu_kmd.c) ---- */
int              init_amdgpu(void);
amdgpu_device_t *amdgpu_get_device(void);
int              amdgpu_is_ready(void);

#ifdef __cplusplus
}
#endif
