#define PX_USER_GFX
#include "../px.h"
#include "drv_proto.h"

#define ATA_DATA        0x00
#define ATA_SECCOUNT    0x02
#define ATA_LBA0        0x03
#define ATA_LBA1        0x04
#define ATA_LBA2        0x05
#define ATA_DEVSEL      0x06
#define ATA_CMD         0x07
#define ATA_STATUS      0x07

#define ATA_SR_BSY      0x80
#define ATA_SR_DF       0x20
#define ATA_SR_DRQ      0x08
#define ATA_SR_ERR      0x01

#define ATA_READ_PIO        0x20
#define ATA_READ_PIO_EXT    0x24
#define ATA_WRITE_PIO       0x30
#define ATA_WRITE_PIO_EXT   0x34
#define ATA_READ_DMA        0xC8
#define ATA_WRITE_DMA       0xCA
#define ATA_FLUSH           0xE7
#define ATA_FLUSH_EXT       0xEA
#define ATA_IDENTIFY        0xEC

#define SVC_Q_CAP       16
#define SVC_SLOT_STRIDE 262144

typedef struct {
    uint8_t  present;
    uint8_t  channel;
    uint8_t  drive;
    uint8_t  lba48;
    uint16_t io;
    uint16_t ctrl;
    uint16_t bmide;
    uint64_t sectors;
    char     model[48];
} IdeDrive;

typedef struct __attribute__((packed)) {
    uint32_t phys;
    uint16_t len;
    uint16_t flags;
} PrdtEntry;

static IdeDrive drives[4];
static int ndrives = 0;
static int active_drv = -1;

static PrdtEntry* prdt = 0;
static uint64_t prdt_phys = 0;
static uint8_t* dma_buf = 0;
static uint64_t dma_phys = 0;

static void ata_delay(uint16_t ctrl) {
    for (int i = 0; i < 4; i++) sys_inb(ctrl);
}

static int ata_wait_bsy(uint16_t io, uint32_t limit) {
    while (limit--) {
        if (!(sys_inb(io + ATA_STATUS) & ATA_SR_BSY)) return 0;
    }
    return -1;
}

static int ata_wait_drq(uint16_t io, uint32_t limit) {
    while (limit--) {
        uint8_t st = sys_inb(io + ATA_STATUS);
        if (st & (ATA_SR_ERR | ATA_SR_DF)) return -1;
        if (!(st & ATA_SR_BSY) && (st & ATA_SR_DRQ)) return 0;
    }
    return -1;
}

static uint32_t pci_read32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t off) {
    uint32_t addr = ((uint32_t)bus << 16) | ((uint32_t)slot << 11) |
                    ((uint32_t)func << 8) | (off & 0xFC) | 0x80000000U;
    sys_outl(0xCF8, addr);
    return sys_inl(0xCFC);
}

static void pci_write32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t off, uint32_t val) {
    uint32_t addr = ((uint32_t)bus << 16) | ((uint32_t)slot << 11) |
                    ((uint32_t)func << 8) | (off & 0xFC) | 0x80000000U;
    sys_outl(0xCF8, addr);
    sys_outl(0xCFC, val);
}

static void find_ide_bars(uint16_t io[2], uint16_t ctrl[2], uint16_t bmide[2]) {
    io[0] = 0x1F0; ctrl[0] = 0x3F6; bmide[0] = 0;
    io[1] = 0x170; ctrl[1] = 0x376; bmide[1] = 0;

    for (int bus = 0; bus < 256; bus++) {
        for (int slot = 0; slot < 32; slot++) {
            if (pci_read32(bus, slot, 0, 0) == 0xFFFFFFFFU) continue;
            uint32_t cls = pci_read32(bus, slot, 0, 0x08);
            if (((cls >> 24) & 0xFF) != 0x01 || ((cls >> 16) & 0xFF) != 0x01) continue;

            uint8_t pif = (cls >> 8) & 0xFF;
            uint32_t cmd = pci_read32(bus, slot, 0, 0x04);
            pci_write32(bus, slot, 0, 0x04, (cmd & 0xFFFF) | 0x05);

            if (pif & 0x01) {
                uint32_t b0 = pci_read32(bus, slot, 0, 0x10);
                uint32_t b1 = pci_read32(bus, slot, 0, 0x14);
                if ((b0 & 1) && (b0 & ~3U)) io[0] = (uint16_t)(b0 & 0xFFFC);
                if ((b1 & 1) && (b1 & ~3U)) ctrl[0] = (uint16_t)((b1 & 0xFFFC) + 2);
            }
            if (pif & 0x04) {
                uint32_t b2 = pci_read32(bus, slot, 0, 0x18);
                uint32_t b3 = pci_read32(bus, slot, 0, 0x1C);
                if ((b2 & 1) && (b2 & ~3U)) io[1] = (uint16_t)(b2 & 0xFFFC);
                if ((b3 & 1) && (b3 & ~3U)) ctrl[1] = (uint16_t)((b3 & 0xFFFC) + 2);
            }
            if (pif & 0x80) {
                uint32_t b4 = pci_read32(bus, slot, 0, 0x20);
                if ((b4 & 1) && (b4 & ~3U)) {
                    uint16_t bm = (uint16_t)(b4 & 0xFFFC);
                    bmide[0] = bm;
                    bmide[1] = bm + 8;
                }
            }
            return;
        }
    }
}

static void probe_drive(uint8_t ch, uint8_t drv, uint16_t io, uint16_t ctrl, uint16_t bmide) {
    sys_outb(ctrl, 0x02);
    sys_outb(io + ATA_DEVSEL, 0xA0 | (drv << 4));
    ata_delay(ctrl);

    if (sys_inb(io + ATA_STATUS) == 0xFF) return;

    sys_outb(io + ATA_SECCOUNT, 0);
    sys_outb(io + ATA_LBA0, 0);
    sys_outb(io + ATA_LBA1, 0);
    sys_outb(io + ATA_LBA2, 0);
    sys_outb(io + ATA_CMD, ATA_IDENTIFY);
    ata_delay(ctrl);

    if (sys_inb(io + ATA_STATUS) == 0) return;
    if (ata_wait_bsy(io, 500000) != 0) return;
    if (sys_inb(io + ATA_LBA1) || sys_inb(io + ATA_LBA2)) return;
    if (ata_wait_drq(io, 500000) != 0) return;

    uint16_t id[256];
    sys_insw(io + ATA_DATA, id, 256);

    IdeDrive* d = &drives[ndrives];
    d->present = 1;
    d->channel = ch;
    d->drive = drv;
    d->io = io;
    d->ctrl = ctrl;
    d->bmide = bmide;
    d->lba48 = (id[83] & (1U << 10)) != 0;

    if (d->lba48) {
        d->sectors = ((uint64_t)id[100]) | ((uint64_t)id[101] << 16) |
                     ((uint64_t)id[102] << 32) | ((uint64_t)id[103] << 48);
    } else {
        d->sectors = ((uint64_t)id[60]) | ((uint64_t)id[61] << 16);
    }

    for (int i = 0; i < 20; i++) {
        d->model[i * 2]     = (char)(id[27 + i] >> 8);
        d->model[i * 2 + 1] = (char)(id[27 + i] & 0xFF);
    }
    d->model[40] = '\0';
    for (int i = 39; i >= 0 && d->model[i] == ' '; i--) d->model[i] = '\0';

    if (active_drv < 0 && d->sectors > 0) active_drv = ndrives;
    ndrives++;
}

static int ata_pio_rw(const IdeDrive* d, int write, uint64_t lba, uint16_t count, uint8_t* buf) {
    if (ata_wait_bsy(d->io, 1000000) != 0) return -2;

    if (d->lba48 || lba >= 0x0FFFFFFFULL) {
        sys_outb(d->io + ATA_DEVSEL, 0x40 | (d->drive << 4));
        ata_delay(d->ctrl);
        sys_outb(d->io + ATA_SECCOUNT, (uint8_t)(count >> 8));
        sys_outb(d->io + ATA_LBA0, (uint8_t)(lba >> 24));
        sys_outb(d->io + ATA_LBA1, (uint8_t)(lba >> 32));
        sys_outb(d->io + ATA_LBA2, (uint8_t)(lba >> 40));
        sys_outb(d->io + ATA_SECCOUNT, (uint8_t)count);
        sys_outb(d->io + ATA_LBA0, (uint8_t)lba);
        sys_outb(d->io + ATA_LBA1, (uint8_t)(lba >> 8));
        sys_outb(d->io + ATA_LBA2, (uint8_t)(lba >> 16));
        sys_outb(d->io + ATA_CMD, write ? ATA_WRITE_PIO_EXT : ATA_READ_PIO_EXT);
    } else {
        sys_outb(d->io + ATA_DEVSEL, 0xE0 | (d->drive << 4) | ((lba >> 24) & 0x0F));
        ata_delay(d->ctrl);
        sys_outb(d->io + ATA_SECCOUNT, (uint8_t)count);
        sys_outb(d->io + ATA_LBA0, (uint8_t)lba);
        sys_outb(d->io + ATA_LBA1, (uint8_t)(lba >> 8));
        sys_outb(d->io + ATA_LBA2, (uint8_t)(lba >> 16));
        sys_outb(d->io + ATA_CMD, write ? ATA_WRITE_PIO : ATA_READ_PIO);
    }

    for (uint16_t s = 0; s < count; s++) {
        if (ata_wait_drq(d->io, 1000000) != 0) return -3;
        if (write) sys_outsw(d->io + ATA_DATA, buf + s * 512U, 256);
        else       sys_insw(d->io + ATA_DATA, buf + s * 512U, 256);
    }

    if (write) {
        sys_outb(d->io + ATA_CMD, d->lba48 ? ATA_FLUSH_EXT : ATA_FLUSH);
        ata_wait_bsy(d->io, 1000000);
    }
    return 0;
}

static int ata_dma_rw(const IdeDrive* d, int write, uint64_t lba, uint16_t count, uint8_t* buf) {
    if (!d->bmide || !prdt || !dma_buf || prdt_phys > 0xFFFFFFFFULL || dma_phys > 0xFFFFFFFFULL)
        return -1;
    if (count == 0 || count > 64 || lba >= 0x0FFFFFFFULL)
        return -1;

    uint32_t bytes = (uint32_t)count * 512U;
    if (write) {
        for (uint32_t i = 0; i < bytes; i++) dma_buf[i] = buf[i];
    }

    uint16_t bm = d->bmide;
    sys_outb(bm, 0x00);
    sys_outb(bm + 2, 0x06);

    prdt[0].phys = (uint32_t)dma_phys;
    prdt[0].len = (uint16_t)bytes;
    prdt[0].flags = 0x8000;
    __asm__ volatile("mfence" ::: "memory");

    sys_outl(bm + 4, (uint32_t)prdt_phys);
    sys_outb(bm, write ? 0x00 : 0x08);

    if (ata_wait_bsy(d->io, 1000000) != 0) return -2;

    sys_outb(d->io + ATA_DEVSEL, 0xE0 | (d->drive << 4) | ((lba >> 24) & 0x0F));
    ata_delay(d->ctrl);
    sys_outb(d->io + ATA_SECCOUNT, (uint8_t)count);
    sys_outb(d->io + ATA_LBA0, (uint8_t)lba);
    sys_outb(d->io + ATA_LBA1, (uint8_t)(lba >> 8));
    sys_outb(d->io + ATA_LBA2, (uint8_t)(lba >> 16));
    sys_outb(d->io + ATA_CMD, write ? ATA_WRITE_DMA : ATA_READ_DMA);
    sys_outb(bm, (write ? 0x00 : 0x08) | 0x01);

    for (uint32_t t = 0; t < 2000000; t++) {
        uint8_t bm_st = sys_inb(bm + 2);
        uint8_t ata_st = sys_inb(d->io + ATA_STATUS);
        if (bm_st & 0x02) {
            sys_outb(bm, 0x00);
            return -3;
        }
        if ((bm_st & 0x04) || (!(bm_st & 0x01) && !(ata_st & ATA_SR_BSY)))
            break;
        __asm__ volatile("pause");
    }

    sys_outb(bm, 0x00);
    if (!write) {
        for (uint32_t i = 0; i < bytes; i++) buf[i] = dma_buf[i];
    }
    return 0;
}

static int ide_rw(int write, uint64_t lba, uint32_t count, uint8_t* buf) {
    if (active_drv < 0) return -19;
    const IdeDrive* d = &drives[active_drv];
    uint32_t done = 0;

    while (done < count) {
        uint16_t chunk = (count - done > 64) ? 64 : (uint16_t)(count - done);
        int rc = ata_dma_rw(d, write, lba + done, chunk, buf + done * 512U);
        if (rc != 0)
            rc = ata_pio_rw(d, write, lba + done, chunk, buf + done * 512U);
        if (rc != 0) return rc;
        done += chunk;
    }
    return 0;
}

int main(int argc, char** argv) {
    (void)argc; (void)argv;

    uint16_t io[2], ctrl[2], bmide[2];
    find_ide_bars(io, ctrl, bmide);

    prdt = (PrdtEntry*)sys_dma_alloc(4096);
    dma_buf = (uint8_t*)sys_dma_alloc(32768);
    if (prdt) prdt_phys = sys_virt_to_phys(prdt);
    if (dma_buf) dma_phys = sys_virt_to_phys(dma_buf);

    for (uint8_t ch = 0; ch < 2; ch++)
        for (uint8_t drv = 0; drv < 2; drv++)
            probe_drive(ch, drv, io[ch], ctrl[ch], bmide[ch]);

    if (active_drv < 0) return 0;

    int shm_id = sys_shm_alloc(SVC_Q_CAP * SVC_SLOT_STRIDE);
    if (shm_id < 0) return -1;
    uint8_t* shm = (uint8_t*)sys_shm_map(shm_id);
    if (!shm) return -2;

    int svc = sys_svc_register("blk.ide", shm_id);
    if (svc < 0) return -3;

    PxSvcReq req;
    for (;;) {
        if (sys_svc_recv(svc, &req) != 0) {
            sys_sleep_ms(1);
            continue;
        }
        if (req.shm_off > (SVC_Q_CAP - 1) * SVC_SLOT_STRIDE) {
            sys_svc_reply(svc, req.req_id, -22, 0);
            continue;
        }
        uint8_t* slot = shm + req.shm_off;
        int64_t ret = -22;
        uint32_t out_len = 0;
        uint64_t total_sec = drives[active_drv].sectors;

        if (req.op == BLK_OP_READ_SECTORS) {
            if (req.arg1 > 0 && req.arg1 <= (SVC_SLOT_STRIDE / 512ULL) &&
                req.arg0 < total_sec && req.arg1 <= (total_sec - req.arg0)) {
                uint64_t bytes = req.arg1 * 512ULL;
                if (bytes <= req.out_cap) {
                    ret = ide_rw(0, req.arg0, (uint32_t)req.arg1, slot);
                    if (ret == 0) out_len = (uint32_t)bytes;
                }
            }
        } else if (req.op == BLK_OP_WRITE_SECTORS) {
            if (req.arg1 > 0 && req.arg1 <= (SVC_SLOT_STRIDE / 512ULL) &&
                req.arg0 < total_sec && req.arg1 <= (total_sec - req.arg0)) {
                uint64_t bytes = req.arg1 * 512ULL;
                if (bytes <= req.data_len)
                    ret = ide_rw(1, req.arg0, (uint32_t)req.arg1, slot);
            }
        } else if (req.op == BLK_OP_INFO && req.out_cap >= sizeof(DrvBlkInfo) && sizeof(DrvBlkInfo) <= SVC_SLOT_STRIDE) {
            DrvBlkInfo info;
            const IdeDrive* d = &drives[active_drv];
            info.total_sectors = d->sectors;
            info.sector_size = 512;
            info.driver_type = BLK_DRV_IDE;
            for (int i = 0; i < 48; i++) info.model[i] = d->model[i];
            uint8_t* p = (uint8_t*)&info;
            for (uint32_t i = 0; i < sizeof(info); i++) slot[i] = p[i];
            out_len = sizeof(info);
            ret = 0;
        }

        sys_svc_reply(svc, req.req_id, ret, out_len);
    }
}
