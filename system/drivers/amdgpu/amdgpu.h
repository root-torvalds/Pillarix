#pragma once

#include <stdint.h>
#include <stddef.h>
#include "amdgpu_ucode.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PCI_VENDOR_ID_AMD           0x1002U

/* PCI config space */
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

/* PCI command bits */
#define PCI_CMD_IO_SPACE            (1U << 0)
#define PCI_CMD_MEM_SPACE           (1U << 1)
#define PCI_CMD_BUS_MASTER          (1U << 2)
#define PCI_CMD_INTX_DISABLE        (1U << 10)

#define PCI_CLASS_DISPLAY           0x03U

/* BAR slots */
#define AMDGPU_BAR_VRAM             0   /* VRAM */
#define AMDGPU_BAR_DOORBELL         2   /* doorbell */
#define AMDGPU_BAR_IO               4   /* legacy I/O */
#define AMDGPU_BAR_MMIO             5   /* MMIO */

/* indirect MMIO (GCN/RDNA) */
#define AMDGPU_MM_INDEX             0x0000U
#define AMDGPU_MM_DATA              0x0001U
#define AMDGPU_MM_INDEX_HI          0x0006U

/* GC/MC */
#define AMDGPU_MM_CONFIG_MEMSIZE    0x150AU /* SI/CIK/VI, MB */
#define AMDGPU_MM_RCC_CONFIG_MEMSIZE 0x0DE3U /* Vega/RDNA, MB */

/* chip families */
typedef enum {
    AMDGPU_FAMILY_UNKNOWN = 0,
    AMDGPU_FAMILY_SI,      /* GCN 1.0 */
    AMDGPU_FAMILY_CIK,     /* GCN 2.0 */
    AMDGPU_FAMILY_VI,      /* GCN 3/4, Polaris */
    AMDGPU_FAMILY_AI,      /* Vega / GCN 5 */
    AMDGPU_FAMILY_NV,      /* RDNA 1-3 */
    AMDGPU_FAMILY_GC_12    /* RDNA 4 */
} amdgpu_family_t;

typedef struct {
    uint64_t phys_addr;
    uint64_t size;
    volatile void *virt;
    int      is_64bit;
    int      is_prefetch;
    int      is_io;
    int      mapped;
} amdgpu_bar_t;

typedef struct {
    uint16_t        device_id;
    amdgpu_family_t family;
    const char     *name;
    const char     *fw_prefix;  /* linux-firmware prefix */
} amdgpu_chip_info_t;

/* VRAM / GART / GPUVM */

#define AMDGPU_PAGE_SIZE        4096ULL
#define AMDGPU_PAGE_SHIFT       12U
#define AMDGPU_VRAM_BLOCK_SIZE  (64ULL * 1024ULL)   /* 64K blocks */
#define AMDGPU_VRAM_MAX_BLOCKS  65536U              /* max 4G tracked */
#define AMDGPU_GART_DEFAULT_SIZE (64ULL * 1024ULL * 1024ULL) /* 64M */

/* GPUVM/GART PTE flags */
#define AMDGPU_PTE_VALID        (1ULL << 0)
#define AMDGPU_PTE_SYSTEM       (1ULL << 1)   /* 1 = sysmem, 0 = VRAM */
#define AMDGPU_PTE_SNOOPED      (1ULL << 2)   /* PCIe snoop */
#define AMDGPU_PTE_TMZ          (1ULL << 4)   /* TMZ */
#define AMDGPU_PTE_EXECUTABLE   (1ULL << 4)   /* X bit on Vega+ */
#define AMDGPU_PTE_READABLE     (1ULL << 5)
#define AMDGPU_PTE_WRITEABLE    (1ULL << 6)
#define AMDGPU_PTE_FRAG(x)      (((uint64_t)(x) & 0x1FULL) << 7)
#define AMDGPU_PTE_PRT          (1ULL << 51)
#define AMDGPU_PTE_ADDR_MASK    0x0000FFFFFFFFF000ULL

/* GPUVM PDE flags */
#define AMDGPU_PDE_VALID        (1ULL << 0)
#define AMDGPU_PDE_BFS(x)       (((uint64_t)(x) & 0x1FULL) << 59) /* fragment size */
#define AMDGPU_PDE_IS_PTE       (1ULL << 54)  /* 2M huge page */

#define AMDGPU_GEM_DOMAIN_VRAM  (1U << 0)
#define AMDGPU_GEM_DOMAIN_GTT   (1U << 1)

typedef struct {
    uint64_t offset;
    uint64_t gpu_addr;
    uint64_t size;
    void    *cpu_addr;
    uint32_t domain;
    int      valid;
} amdgpu_bo_t;

typedef struct {
    uint64_t base_phys;
    uint64_t total_size;
    uint64_t managed_size;
    uint32_t total_blocks;
    uint32_t used_blocks;
    uint32_t next_hint;
    uint8_t  bitmap[AMDGPU_VRAM_MAX_BLOCKS / 8];
} amdgpu_vram_alloc_t;

/* GART: flat 4K DMA page table */
typedef struct {
    uint64_t    table_size;
    uint32_t    num_gpu_pages;
    uint64_t    gpu_mc_base;
    uint64_t   *cpu_table;
    uint64_t    phys_table;
    amdgpu_bo_t table_bo;
    int         ready;
} amdgpu_gart_t;

/* 2-level GPUVM (PDB -> PTB -> 4K PTE) */
#define AMDGPU_VM_PTB_ENTRIES   512U    /* 2M per PTB */
#define AMDGPU_VM_MAX_PTBS      512U    /* 1G VA space */

typedef struct {
    uint64_t   *pdb_cpu;
    uint64_t    pdb_phys;
    uint64_t   *ptb_cpu[AMDGPU_VM_MAX_PTBS];
    uint64_t    ptb_phys[AMDGPU_VM_MAX_PTBS];
    uint64_t    va_base;
    uint64_t    va_size;
    uint32_t    mapped_pages;
    int         ready;
} amdgpu_vm_t;

typedef struct {
    int                 present;
    int                 initialized;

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

    amdgpu_bar_t        bars[6];
    volatile uint32_t  *mmio;
    uint64_t            mmio_size;
    volatile uint32_t  *doorbell;
    uint64_t            doorbell_size;
    uint64_t            vram_phys;
    uint64_t            vram_aper_size;
    uint64_t            vram_real_size;
    uint64_t            vram_mc_base;   /* usually 0xF400000000 or 0 */

    amdgpu_ucode_set_t  ucode;

    amdgpu_vram_alloc_t vram;
    amdgpu_gart_t       gart;
    amdgpu_vm_t         kernel_vm;
} amdgpu_device_t;

void amdgpu_log_str(const char *s);
void amdgpu_log_hex(uint64_t val);
void amdgpu_log_dec(uint64_t val);
void amdgpu_log_kv_hex(const char *key, uint64_t val);
void amdgpu_log_kv_str(const char *key, const char *val);

int      amdgpu_pci_probe(amdgpu_device_t *adev);
int      amdgpu_pci_map_bars(amdgpu_device_t *adev);
uint32_t amdgpu_rreg32(const amdgpu_device_t *adev, uint32_t reg_idx);
void     amdgpu_wreg32(const amdgpu_device_t *adev, uint32_t reg_idx, uint32_t val);
uint32_t amdgpu_rreg32_pcie(const amdgpu_device_t *adev, uint32_t reg_addr);
void     amdgpu_wreg32_pcie(const amdgpu_device_t *adev, uint32_t reg_addr, uint32_t val);
void     amdgpu_doorbell_write(const amdgpu_device_t *adev, uint32_t dw_offset, uint32_t val);
const amdgpu_chip_info_t *amdgpu_lookup_chip(uint16_t device_id);

int  amdgpu_ucode_load_all(amdgpu_device_t *adev);
void amdgpu_ucode_release_all(amdgpu_device_t *adev);
int  amdgpu_ucode_is_ready(const amdgpu_device_t *adev);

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

int              init_amdgpu(void);
amdgpu_device_t *amdgpu_get_device(void);
int              amdgpu_is_ready(void);

#ifdef __cplusplus
}
#endif
