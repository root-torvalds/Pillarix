#include "kernel.h"

#define RESET_CTRL_PORT        0xCF9
#define RESET_PREP_VAL         0x02
#define RESET_EXEC_VAL         0x06

#define SMI_CMD_PORT           0xB2
#define SMI_ACPI_DISABLE       0x07
#define QEMU_SHUTDOWN_PORT     0x604
#define QEMU_SHUTDOWN_VAL      0x2000

#define PCI_CFG_ADDR_PORT      0xCF8
#define PCI_CFG_DATA_PORT      0xCFC
#define PIIX4_PMBASE_REG       0x8000F840U
#define ACPI_PM1_CNT_OFFSET    0x04
#define ACPI_SLP_EN            0x2000
#define ACPI_SLP_TYP_S5        0x1C00

#define SCANCODE_LSHIFT_MAKE   0x2A
#define SCANCODE_RSHIFT_MAKE   0x36
#define SCANCODE_LSHIFT_BREAK  0xAA
#define SCANCODE_RSHIFT_BREAK  0xB6
#define SCANCODE_ENTER         0x1C
#define SCANCODE_BACKSPACE     0x0E
#define SCANCODE_SPACE         0x39

volatile int has_keyboard_event = 0;
volatile int has_mouse_event = 0;
volatile uint8_t last_scancode = 0;

static const char kbd_make_normal[256] = {
    [0x02] = '1',  [0x03] = '2',  [0x04] = '3',  [0x05] = '4',  [0x06] = '5',
    [0x07] = '6',  [0x08] = '7',  [0x09] = '8',  [0x0A] = '9',  [0x0B] = '0',
    [0x0C] = '-',  [0x0D] = '=',  [0x29] = '`',  [0x1A] = '[',  [0x1B] = ']',
    [0x27] = ';',  [0x28] = '\'', [0x33] = ',',  [0x34] = '.',  [0x35] = '/',
    [0x2B] = '\\', [0x1E] = 'a',  [0x30] = 'b',  [0x2E] = 'c',  [0x20] = 'd',
    [0x12] = 'e',  [0x21] = 'f',  [0x22] = 'g',  [0x23] = 'h',  [0x17] = 'i',
    [0x24] = 'j',  [0x25] = 'k',  [0x26] = 'l',  [0x32] = 'm',  [0x31] = 'n',
    [0x18] = 'o',  [0x19] = 'p',  [0x10] = 'q',  [0x13] = 'r',  [0x1F] = 's',
    [0x14] = 't',  [0x16] = 'u',  [0x2F] = 'v',  [0x11] = 'w',  [0x2D] = 'x',
    [0x15] = 'y',  [0x2C] = 'z'
};

static const char kbd_make_shift[256] = {
    [0x02] = '!',  [0x03] = '@',  [0x04] = '#',  [0x05] = '$',  [0x06] = '%',
    [0x07] = '^',  [0x08] = '&',  [0x09] = '*',  [0x0A] = '(',  [0x0B] = ')',
    [0x0C] = '_',  [0x0D] = '+',  [0x29] = '~',  [0x1A] = '{',  [0x1B] = '}',
    [0x27] = ':',  [0x28] = '"',  [0x33] = '<',  [0x34] = '>',  [0x35] = '?',
    [0x2B] = '|',  [0x1E] = 'A',  [0x30] = 'B',  [0x2E] = 'C',  [0x20] = 'D',
    [0x12] = 'E',  [0x21] = 'F',  [0x22] = 'G',  [0x23] = 'H',  [0x17] = 'I',
    [0x24] = 'J',  [0x25] = 'K',  [0x26] = 'L',  [0x32] = 'M',  [0x31] = 'N',
    [0x18] = 'O',  [0x19] = 'P',  [0x10] = 'Q',  [0x13] = 'R',  [0x1F] = 'S',
    [0x14] = 'T',  [0x16] = 'U',  [0x2F] = 'V',  [0x11] = 'W',  [0x2D] = 'X',
    [0x15] = 'Y',  [0x2C] = 'Z'
};

static void boot_log(int y, const char *msg) {
    printf(msg, 50, y, 255, 255, 0, 255);
    swapBuffers(0);
}

void sys_reset(void) {
    outb(RESET_CTRL_PORT, RESET_PREP_VAL);
    io_wait();
    outb(RESET_CTRL_PORT, RESET_EXEC_VAL);
    for (;;) {
        __asm__ volatile("hlt");
    }
}

void sys_shutdown(void) {
    outw(SMI_CMD_PORT, SMI_ACPI_DISABLE);
    io_wait();
    outw(QEMU_SHUTDOWN_PORT, QEMU_SHUTDOWN_VAL);
    io_wait();

    outl(PCI_CFG_ADDR_PORT, PIIX4_PMBASE_REG);
    io_wait();
    uint32_t pmbase = inl(PCI_CFG_DATA_PORT) & 0xFFFEU;
    io_wait();

    if (pmbase != 0) {
        outw((uint16_t)(pmbase + ACPI_PM1_CNT_OFFSET), ACPI_SLP_EN | ACPI_SLP_TYP_S5);
        io_wait();
    }

    __asm__ __volatile__("cli; hlt");
}

void init_kernel(BootInfo *info) {
    init_gdt();
    boot_log(150, "[KERNEL] Initializing GDT...");
    init_idt();
    boot_log(180, "[KERNEL] Initializing IDT...");
    disable_pic();
    boot_log(210, "[KERNEL] Disable PIC...");
    init_local_apic();
    boot_log(240, "[KERNEL] Initializing LAPIC...");
    init_apic(info);
    boot_log(270, "[KERNEL] Parsing ACPI MADT...");
    init_scheduler();
    boot_log(300, "[KERNEL] Initializing Scheduler...");
    init_lapic_timer(0);
    boot_log(330, "[KERNEL] Calibrating LAPIC timer (1000 Hz)...");
    init_smp();
    boot_log(360, "[KERNEL] Starting SMP cores...");
    init_ioapic();
    boot_log(390, "[KERNEL] Initializing I/O APIC...");
    init_mouse();
    boot_log(420, "[KERNEL] Initializing mouse...");
    io_apic_set_redirect(1, 33);
    init_intel_hda();
    boot_log(450, "[KERNEL] Initializing Intel HDA...");
    init_ahci();
    boot_log(480, "[KERNEL] Initializing AHCI...");
}

int kbd_wait_char(void) {
    static int shift = 0;

    for (;;) {
        uint64_t flags = spin_lock_irqsave(&kbd_lock);
        if (kbd_head == kbd_tail) {
            spin_unlock_irqrestore(&kbd_lock, flags);
            __asm__ volatile("sti; hlt");
            continue;
        }
        uint8_t sc = kbd_ring_buffer[kbd_tail];
        kbd_tail = (kbd_tail + 1) & (KBD_BUFFER_SIZE - 1);
        spin_unlock_irqrestore(&kbd_lock, flags);

        if (sc == SCANCODE_LSHIFT_MAKE || sc == SCANCODE_RSHIFT_MAKE) {
            shift = 1;
            continue;
        }
        if (sc == SCANCODE_LSHIFT_BREAK || sc == SCANCODE_RSHIFT_BREAK) {
            shift = 0;
            continue;
        }
        if (sc == SCANCODE_ENTER) return '\n';
        if (sc == SCANCODE_BACKSPACE) return '\b';
        if (sc == SCANCODE_SPACE) return ' ';

        char c = shift ? kbd_make_shift[sc] : kbd_make_normal[sc];
        if (c != '\0') {
            return (int)(unsigned char)c;
        }
    }
}

static void launch_builtin_drivers(void) {
#if defined(__has_include)
#  if __has_include("../../../build/builtin_drivers.h")
#    include "../../../build/builtin_drivers.h"
#    define PILLARIX_HAS_BUILTIN_DRIVERS 1
#  endif
#endif
#ifdef PILLARIX_HAS_BUILTIN_DRIVERS
    if (HAS_BUILTIN_IDE_DRV && builtin_ide_drv_len > 0) {
        px_spawn_from_memory("/drivers/ide_drv", builtin_ide_drv_plx, builtin_ide_drv_len, 0);
    }
    if (HAS_BUILTIN_VIRTIO_DRV && builtin_virtio_drv_len > 0) {
        px_spawn_from_memory("/drivers/virtio_drv", builtin_virtio_drv_plx, builtin_virtio_drv_len, 0);
    }
    for (int w = 0; w < 20; w++) {
        sched_yield();
    }
#endif
}

void __attribute__((ms_abi)) kernel_main(BootInfo *info) {
    if (!info) {
        for (;;) {
            __asm__ __volatile__("hlt");
        }
    }

    initScreenDriver(info);
    fillScreen(0, 0, 0, 255);
    swapBuffers(0);
    init_kernel(info);

    printf("[KERNEL] Initializing Hybrid VirtIO Core...", 50, 510, 255, 255, 0, 255);
    virtio_core_init();
    printf("OK", 420, 510, 0, 255, 0, 255);
    swapBuffers(0);

    printf("[KERNEL] Initializing AMDGPU KMD (Stage 0)...", 50, 540, 255, 255, 0, 255);
    if (init_amdgpu() == 0) {
        printf("OK", 450, 540, 0, 255, 0, 255);
    } else {
        printf("NONE", 450, 540, 180, 180, 180, 255);
    }
    swapBuffers(0);

    for (volatile int i = 0; i < 10000000; i++) {
        __asm__ volatile("nop");
    }
    __asm__ volatile("sti");

    launch_builtin_drivers();

    fillScreen(0, 0, 0, 255);
    printf("SMP Cores online:", 0, 100, 0, 255, 100, 255);
    print_hex((uint32_t)smp_cpu_count(), 200, 100);
    swapBuffers(0);

    static const char *const shell_paths[] = {
        "/apps/core/init",
        "/apps/core/sh",
        "/apps/core/sh.plx",
        "/sh.plx",
        "/sh"
    };
    const int num_paths = (int)(sizeof(shell_paths) / sizeof(shell_paths[0]));

    for (;;) {
        int tid = -1;
        int y = 140;
        for (int p = 0; p < num_paths; p++) {
            printf("[KERNEL] Trying:", 15, y, 200, 200, 200, 255);
            printf(shell_paths[p], 190, y, 100, 200, 255, 255);
            swapBuffers(0);

            tid = px_spawn(shell_paths[p]);
            if (tid >= 0) {
                break;
            }

            printf("err:", 420, y, 255, 80, 80, 255);
            print_hex((uint32_t)tid, 470, y);
            swapBuffers(0);
            y += 20;
        }

        if (tid >= 0) {
            uint64_t code = px_wait(tid);
            fillScreen(0, 0, 0, 255);
            printf("[KERNEL] Shell exited, code:", 15, 20, 255, 255, 0, 255);
            print_hex((uint32_t)code, 310, 20);
            swapBuffers(0);
        } else {
            printf("Failed to start shell (-3=not found, -4=bad PLX, -5=vm_map)", 15, y + 20, 255, 80, 80, 255);
            swapBuffers(0);
            for (;;) {
                __asm__ volatile("hlt");
            }
        }
    }
}

uint64_t rs_spin_lock_irqsave(spinlock_t *lock) {
    return spin_lock_irqsave(lock);
}

void rs_spin_unlock_irqrestore(spinlock_t *lock, uint64_t flags) {
    spin_unlock_irqrestore(lock, flags);
}
