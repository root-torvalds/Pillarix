# Pillarix OS

64-битная операционная система для архитектуры `x86_64` с загрузкой через UEFI, гибридным ядром на C/Rust и поддержкой статических приложений на базе `musl` и Qt 6.

## Архитектура

- `boot/` — UEFI-загрузчик (`bootloader.c`), инициализация GOP и передача `BootInfo` ядру.
- `system/kernel/` — базовые подсистемы ядра:
  - `kernel/` — точка входа `kernel_main`, SMP, планировщик (`sched.c`), спинлоки, базовые примитивы.
  - `alloc/` — аллокатор кучи ядра.
  - `idt/` — ACPI/MADT, LAPIC, I/O APIC, обработчики прерываний (`interrupts.asm`).
  - `syscalls/` — GDT, загрузчик процессов PLX0/ELF64 и менеджер виртуальной памяти (`exec.c`).
- `system/drivers/` — драйверы устройств: AHCI (`fs/ahci.c`), PS/2 клавиатура и мышь, Intel HDA, VirtIO PCI / VirtIO GPU.
- `system/graphic/` — вывод в framebuffer/VirtIO, шрифтовой рендеринг, диспетчер курсора и примитивы графики.
- `rust/src/` — подсистемы ядра на Rust (`#![no_std]`):
  - `ext4/` — драйвер файловой системы ext4 (чтение, запись, аллокация блоков/инодов, директории, базовый журнал JBD2).
  - `posix/` — слой совместимости с Linux/POSIX ABI (файловые дескрипторы, `mmap`/`munmap`, `clone`/`fork`, `futex`, `poll`, `eventfd`, `memfd`, PTY, `AF_UNIX`-сокеты).
  - `syscall.rs` — таблица и диспетчеризация системных вызовов (`int 0x80` и `syscall`).
- `user/` — пользовательское окружение:
  - `de/` — графическая оболочка **AetherDE** (freestanding C).
  - `qpa_pillarix/` — QPA-плагин интеграции Qt 6 с оконным менеджером Pillarix.
  - `pillarix_shell.cpp`, `de_term_qt.cpp`, `de_qt_apps.cpp` — приложения на Qt 6.
  - `cc.c`, `sh.c`, `msh.c`, `edit.c` — консольные утилиты и оболочки.

## Сборка и запуск

Зависимости для сборки ядра: `x86_64-w64-mingw32-gcc`, `nasm`, `cargo` (target `x86_64-unknown-uefi`), `xorriso`, `mtools`, `qemu-system-x86_64`.

```sh
make build   # сборка BOOTX64.EFI и образа pillarix.iso
make run     # запуск в QEMU
make de      # сборка AetherDE и запись на disk.img
```

Для сборки C++17 и Qt 6 приложений используются `./build_toolchain.sh` и `./build_qt6.sh`.
