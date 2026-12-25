# Pillarix 🚀

<p align="center">
  <img src="images/pillarix.png" alt="Pillarix Logo" width="250">
</p>

<p align="center">
  <img src="https://shields.io" alt="License">
  <img src="https://shields.io" alt="Stars">
  <img src="https://shields.io" alt="Issues">
</p>

---

## 🌍 Language / Язык
* [English](#english)
* [Русский](#русский)

---

## English

### 📝 About the Project
**Pillarix** is an independent, lightweight 64-bit operating system for the **x86_64** architecture, built from scratch by a single developer. The compiled image weighs around **64.4 MiB (67,551,232 bytes)**.

The system boots via a **custom UEFI bootloader** (`boot/bootloader.c`), switches to **64-bit long mode**, uses **ACPI/MADT, LAPIC (1000 Hz calibrated timer), and I/O APIC**, and runs on **SMP** with per-CPU runqueues. Testing is performed both in the **QEMU** emulator and on real hardware (**Intel Celeron**).

### 🛠️ Built With
* **C & C++** — Kernel core, device drivers, graphics, and user-space C++17 / Qt 6 GUI apps.
* **Assembly (NASM)** — Low-level initialization, interrupt stubs (`interrupts.asm`), and user-space entry (`crt0.asm`).
* **Rust (`#![no_std]`)** — `ext4` filesystem driver, Linux/POSIX compatibility layer, modular syscall dispatch (`rust/src/syscall/`), SHM-based IPC service bus, and synchronization primitives.
* **musl & Qt 6** — Cross-toolchain supporting both static and shared (`QT6_SHARED=1`) user-space applications.
* **Vim** — The primary IDE used for development.

### ✨ Current Features
* 📺 **High-Res Graphics:** GOP UEFI framebuffer with full RGBA support, **VirtIO GPU** (with **VirGL** acceleration support), and initial **AMDGPU** bring-up.
* 🖱️ **GUI & Desktop Environment:** Working mouse cursor, **Qt 6** compositor (`px_compositor`) and desktop shell (`px_shell`), QPA plugins (`qpa_pillarix` and `qpa_pillarix_fb`), plus the freestanding C desktop environment **AetherDE** (panel, dock, launcher, login, built-in apps).
* 🗂️ **Filesystem:** **ext4** driver in Rust with read/write support, block/inode allocation, directories, basic JBD2 journaling, and `mkfs.ext4`.
* ⚙️ **Kernel & POSIX Layer:** Hybrid C/Rust kernel with a frozen C ABI (`include/uapi/`), per-process `mm_rwlock`, `W^X` (`PTE_NX`), SMAP-aware safe `uaccess`, TLB shootdown, and POSIX compatibility (`mmap`/`munmap`, `clone`/`fork`, `futex`, `poll`, `eventfd`, `memfd`, PTY, `AF_UNIX` sockets).
* 🔌 **Drivers:** AHCI (SATA), PS/2 keyboard & mouse, VirtIO PCI/GPU, basic Intel HDA initialization/playback, AMDGPU bring-up, and user-space PLX drivers (`ide_drv`, `virtio_drv`, `mkfs_ext4`).

### 🗺️ Roadmap
- [x] Custom UEFI Bootloader & 64-bit Long Mode transition
- [x] Interrupt handling (ACPI/MADT, LAPIC, I/O APIC)
- [x] GOP UEFI RGBA Graphics & VirtIO GPU (VirGL)
- [x] Taskbar, Mouse Cursor, AetherDE & Qt 6 Compositor (`px_compositor` / `px_shell`)
- [x] Ext2 / Ext4 File system (read/write, basic JBD2 journaling)
- [x] VirtIO driver (PCI / GPU / VirGL)
- [x] Rust integration (`#![no_std]` kernel modules: ext4, POSIX layer, syscall dispatch, IPC)
- [x] Multi-tasking and SMP optimization (per-CPU runqueues, ticket/`rwlock_t`, TLB shootdown)
- [x] `musl` & Qt 6 user-space support (static and shared)
- [ ] Full sound stack *(basic Intel HDA init & tone playback already implemented)*

### 🤝 Contributing
The project frequently faces low-level development challenges. If you want to help, contributors are more than welcome!

Ideally, you should have a deep understanding of **system languages** (C, C++, Rust, Assembly) and low-level development concepts. Feel free to open issues or submit PRs. My TikTok: https://www.tiktok.com/@_analos_?is_from_webapp=1&sender_device=pc !

---

## Русский

### 📝 О проекте
**Pillarix** — это независимая, легковесная 64-битная операционная система для архитектуры **x86_64**, разрабатываемая с нуля силами одного человека. Вес готового образа составляет всего **64,4 МиБ (67 551 232 байта)**.

Система запускается через **собственный UEFI-загрузчик на C** (`boot/bootloader.c`), успешно переходит в **длинный 64-битный режим**, работает с прерываниями через **APIC/IOAPIC** (таймер 1000 Гц) и поддерживает **SMP**. Тестирование проекта проходит как в эмуляторе **QEMU**, так и на реальном железе (**Intel Celeron**).

### 🛠️ Стек технологий
* **C & C++** — Ядро, драйверы, графика и пользовательские GUI-приложения на C++17 / Qt 6.
* **Assembly (NASM)** — Низкоуровневая инициализация, обработчики прерываний (`interrupts.asm`) и точка входа user-space (`crt0.asm`).
* **Rust (`#![no_std]`)** — Драйвер файловой системы ext4, POSIX-слой совместимости, модульная диспетчеризация сисколлов (`rust/src/syscall/`), IPC-шина на SHM и примитивы синхронизации.
* **musl & Qt 6** — Кросс-тулчейн с поддержкой статических и динамических (`QT6_SHARED=1`) приложений.
* **Vim** — Основной инструмент, в котором пишется код ОС.

### ✨ Что уже реализовано
* 📺 **Графика высокого разрешения:** GOP графика с полноценной поддержкой RGBA-цветов, **VirtIO GPU** (с поддержкой **VirGL**) и базовый старт **AMDGPU**.
* 🖱️ **GUI и рабочий стол:** Рабочий курсор мыши, **Qt 6** композитор (`px_compositor`), оболочка (`px_shell`), QPA-плагины (`qpa_pillarix`, `qpa_pillarix_fb`), а также freestanding-оболочка **AetherDE** (панель, док, лаунчер, логин).
* 🗂️ **Файловая система и драйверы:** Драйвер **ext4** на Rust (чтение, запись, аллокация блоков/инодов, базовый журнал JBD2, `mkfs.ext4`), AHCI (SATA), PS/2 клавиатура и мышь, базовый Intel HDA и user-space PLX-драйверы (`ide_drv`, `virtio_drv`).
* ⚙️ **Ядро и совместимость:** Единый C ABI (`include/uapi/`), SMP с per-CPU runqueues, `mm_rwlock`, `W^X` (`PTE_NX`), SMAP-безопасный `uaccess` и Linux/POSIX ABI (`mmap`, `clone`/`fork`, `futex`, `poll`, `eventfd`, `memfd`, PTY, `AF_UNIX`-сокеты).

### 🗺️ План развития (Roadmap)

- [x] 1.1. Создание MBR-загрузчика на NASM (512 байт, сигнатура 0xAA55).
- [x] 1.2. Настройка вывода символов через прерывание BIOS INT 10h (функция 0x0E).
- [x] 1.3. Написание скрипта автоматизации сборки (Makefile) и запуск бинарного образа в QEMU.
- [x] 1.4. Перенос загрузчика на физическую USB-флешку и успешный тест на реальном ПК.

- [x] 2.1. Описание таблицы дескрипторов сегментов (GDT) для кода, данных и стека.
- [x] 2.2. Установка бита PE в регистре CR0 и выполнение дальнего прыжка (Far Jump) для очистки конвейера процессора.
- [x] 2.3. Открытие адресной линии A20 через контроллер клавиатуры (порт 0x64) или Fast A20 (порт 0x92).
- [x] 2.4. Прямой вывод символов в текстовую видеопамять VGA (запись байт по адресу 0x000B8000).

- [x] 3.1. Конфигурация GCC/Clang для сборки "freestanding" (без стандартной библиотеки, флагов -ffreestanding, -nostdlib).
- [x] 3.2. Написание скрипта линкера (linker.ld) для выравнивания секций ядра (.text, .data, .bss) в памяти.
- [x] 3.3. Создание таблицы векторов прерываний (IDT) и регистрация обработчиков исключений процессора (ISR 0-31).
- [x] 3.4. Перепрограммирование контроллера прерываний PIC 8259 (сдвиг базовых векторов IRQ 0-15 на диапазон 0x20-0x2F).
- [x] 3.5. Реализация обработки прерывания таймера (IRQ 0) и клавиатуры (IRQ 1, чтение скан-кодов из порта 0x60).

- [x] 4.1. Парсинг карты памяти (E820) от BIOS для определения доступных физических адресов.
- [x] 4.2. Написание аллокатора физических страниц (Physical Page Allocator) на основе битовой карты (Bitmap).
- [x] 4.3. Настройка каталогов и таблиц страниц (Paging) для изоляции памяти ядра и пользовательского пространства.
- [x] 4.4. Реализация базовой кучи (Kernel Heap) через алгоритмы Kmalloc/Kfree (например, на основе списков свободных блоков).
- [x] 4.5. Создание структуры управления процессом (PCB - Process Control Block) для хранения регистров.
- [x] 4.6. Написание планировщика задач (Scheduler) на базе прерывания таймера IRQ 0 для переключения контекста (Context Switch).

- [x] 5.1. Написание драйвера ATA PIO для чтения и записи секторов жесткого диска через порты ввода-вывода.
- [x] 5.2. Реализация парсера файловой системы FAT32 или создание собственной простой ФС (чтение суперблока, инодов, директорий).
- [x] 5.3. Создание интерфейса системных вызовов (Syscalls) через инструкцию INT 0x80 или Sysenter.
- [x] 5.4. Написание пространства пользователя (User Space): изоляция процессов в кольце защиты Ring 3.

- [x] 6.1. Написание UEFI-загрузчика на C/Rust (вместо устаревшего BIOS) с использованием протокола GOP (Graphics Output Protocol).
- [x] 6.2. Переключение процессора в 64-битный режим (Long Mode) с пятиуровневым пейджингом (Paging).
- [x] 6.3. Перепрограммирование контроллеров прерываний на современные стандарты APIC и IOAPIC.

- [x] 7.1. Создание линейного кадрового буфера (Linear Framebuffer) для отрисовки пикселей в высоком разрешении.
- [x] 7.2. Разработка шрифта фиксированной ширины (парсинг .psf матриц) для вывода текста в графическом режиме.
- [x] 7.3. Инициализация PS/2 или USB контроллера мыши, перехват прерывания IRQ 12.
- [x] 7.4. Создание логики курсора: сохранение пикселей под мышью в буфер, отрисовка стрелки, восстановление фона при движении.
- [x] 7.5. Написание оконного композитора (Window Compositor) с поддержкой двойной буферизации (Double Buffering) для избежания мерцания.

- [x] 8.1. Реализация POSIX-вызовов (`fork`/`clone`, `execve`, `open`, `read`, `write`, `mmap`, `futex`, `poll`, `AF_UNIX`) для совместимости со стандартным софтом Unix.
- [x] 8.2. Портирование стандартной библиотеки Си (`musl`) и Qt 6 (статическая и динамическая сборка через `./build_toolchain.sh` и `./build_qt6.sh`).
- [ ] 8.3. Сборка и запуск внутри ОС сторонних утилит: компилятора GCC, командной оболочки Bash и игры DOOM.

- [ ] 9.1. Разработка шины драйверов: написание стека USB (XHCI), протоколов NVMe и сетевых карт (Intel e1000/Realtek).
- [ ] 9.2. Разработка микроядерной или гибридной архитектуры, где драйверы видеокарты и сети работают в изолированном User Space *(первые PLX-драйверы `ide_drv`, `virtio_drv`, `mkfs_ext4` уже есть)*.
- [ ] 9.3. Написание собственной объектно-ориентированной подсистемы API для приложений (аналог Win32, WinRT) с поддержкой ABI.
- [ ] 9.4. Интеграция подсистемы безопасности: мандатный контроль доступа, изоляция процессов через песочницы (AppContainer), поддержка шифрования дисков на базе аппаратного чипа TPM 2.0.
- [ ] 9.5. Создание высокопроизводительного графического движка с аппаратным ускорением (DirectX/Vulkan-подобный слой для GPU).
- [ ] 9.6. Внедрение подсистемы ИИ (AI Runtime) на уровне ядра: создание планировщика задач, распределяющего нагрузку между CPU, GPU и NPU (Neural Processing Unit), и интеграция локальных LLM-моделей в поисковые и системные службы.

### 🛠 Как помочь проекту (Даже если вы не писали ОС)

Проекту AnalOS нужны узкие специалисты. Вам не нужно знать, как устроен UEFI или GOP. Вы можете помочь в конкретных изолированных модулях:

* Для знатоков Rust/C++ (Алгоритмы): Нужна помощь с доработкой и стабилизацией драйвера файловой системы Ext3/Ext4 на железе (базовый драйвер на Rust уже есть). https://github.com/larcenkokirill91-max/Pillarix-OS/issues/1#issue-4850119476.
* Для любителей графики (C/C++): У нас готов вывод пикселей через GOP. Нужно написать простую библиотеку для отрисовки оконных виджетов (кнопки, текстовые поля) поверх нашего фреймбуфера. А если вы ещё хорошо разбираетесь в том как можно связать C и C++ код то вы нам очень нужны. https://github.com/larcenkokirill91-max/Pillarix-OS/issues/2#issue-4850154421.
* Для низкоуровневых хардкорщиков (Asm/C): Нужно провести аудит обработчиков прерываний в IDT и помочь пофиксить баги. https://github.com/larcenkokirill91-max/Pillarix-OS/issues/3#issue-4850171761.

---
<p align="center">Разработано с ❤️ для open-source сообщества.</p>


Давайте заглянем в историю Pillarix поподробнее. Первая версия Pillarix (на тот момент AnalOS) - 1.1.0 была опубликована 14-го марта 2026 года, тогда она просто выводила следующий текст:
AnalOS-NG: Press any key to boot...
Loading kernel...
SKernel loaded, jumping...
Эти строки были написаны для проверки, первая буква которая перекрывала A в слове AnalOS-NG была K но могла быть другой если произошла ошибка, AnalOS-NG означает новейшую на тот момент версию AnalOS, она тестировалась в QEMU, давайте перейдём к версии 1.2.2, тогда она выводила данный текст:
AnalOS-NG Kernel v1.0

=====================

Hello, world!
Если вы подумали что надпись v1.0 это ошибка, это не так, она была написана случайно ведь тогда ещё не было того счёта версий поэтому все версии вплоть до 3.x.x были обозначены как v1.0, ничего нового не произошло, она всё таже тестировалась в QEMU. Тут мы уже подходим к версии 2.3.1, здесь она тоже объявлена как v1.0 хоть это и не так, не переживайте, скоро она станет на своё место, вот что она выводила:
AnalOS-NG Shell v1.0

====================

Commands: help, clear, echo, reboot
И курсор в виде >, как мы можем увидить тут уже можно вводить команды и тут они есть! Это настоящий прорыв ведь на тот момент были написаны только вывод текста и переход в защищённый режим, а тут уже и драйвер клавиатуры с рабочими командами, команда help выводила список комманд, clear очищала экран, echo выводила следующий текст например так: echo hello world вывод: hello world. Ещё была команда reboot, она перезагружала систему, не ПК! Только ОС для очистки и если начала бы лагать то после reboot перестала бы. Она была выпущена 16-ого марта 2026 года, да, прошлая версия 15-ого марта, обновления выходили каждый день. Давайте плавно переходить к AnalOS 2.4.3, здесь особо ничего не изменилось, только слегка поменялось реагирование на неопознанные комманды и пофиксились баги. Следующая версия стала началом той которую можно увидеть сейчас, это версия 3.5.4, это уже 3.x.x поэтому как я и обещал тут уже нету надписи v1.0, она выводило это:
AnalOS-NG Keyboard Test

=======================

Loading IDT... OK
Initializing keyboard... OK

DEBUG: Watch top-right corner for hex code
Press keys to see scancode in hex
Press ESC to continue shell

Также этот текст был на голубом фоне, добавилась команда uname -r которая выводила версию и имя, больше ничего особенного не добавилось, ОС всё ещё тестируется в QEMU. Давайте посмотрим на AnalOS 3.6.7, туда добавилась ФС, только на RAM диске но на тот момент это уже было неплохо, кстати начиная с этой ОС обновление стали выходить каждые 2 дня а иногда и больше, была причина и эта версия вышла только 5-ого мая 2026 года, туда добавились команды touch ls и новые цвета для текста, для системного - жёлтый, для привественной надписи - белый, для ввода или одобрения - зелёный. В версии 3.7.2 практически ничего не поменялось, вот уже в версии 3.8.4 всё кардинально изменилось, была сделана графика, пока что она просто выводила 3 квадрата, красный зелёный и синий ну и в основном это всё. В версии 3.9.7 AnalOS начала тестироваться на реальном ПК, были сделаны 3 буквы? ABC и возможность их ввода, эта версия была написана 30-ого мая. В версии 3.10.2 ничего кроме цветовой гаммы и улучшенного принятия ввода не изменилось, идём дальше. Тут начинается эпоха widnows, были использовани их основные вета, даже панель задач снизу не из белого а из 229 236 253 по RGB. Потом я решил перейти на GOP графику как у винды, сделал полупрозрачный полу таскбар, полу док бар и красивые обои. Затем решил убрать всю сложную графику и теперь у нас простой ввод команд но при любом удобном случае можно легко вывести картинку на экран. В обновлении 4L-RC были добавлены системные вызовы int 80, ring 3, своя библиотека, композитор и оконный менеджер с небольшим количеством свежих и удобных команд.

Как запустить:
1. Если вы хотите проще то скачайте в релизах ISO образ, disk.img и OVMF.fd, если сложнее то скачивайте сразу весь код
2. Установите QEMU если ещё он не установлен.
3. Если вы выбрали простой путь, в папке с со скачанным материалом введите команду:
```sh
qemu-system-x86_64 \
		-machine q35 \
		-smp 6 \
		-enable-kvm \
		-bios ./OVMF.fd \
		-m 1024M \
		-vga none \
		-device virtio-gpu-gl-pci,xres=1920,yres=1080 \
		-display sdl,gl=on \
		-net none \
		-serial stdio \
		-cdrom pillarix.iso \
		-drive id=ahcidisk,file=disk.img,if=none,format=raw,cache=writethrough \
		-device ahci,id=ahci \
		-device ide-hd,drive=ahcidisk,bus=ahci.0 \
		-audiodev pipewire,id=snd0 \
		-device intel-hda \
		-device hda-output,audiodev=snd0 \
		-d int,cpu_reset \
		-D qemu.log
```
*(Если на вашей системе нет OpenGL для VirtIO GPU — можно запустить через `make run-gpu VIRTIO_GL=0` или заменить `virtio-gpu-gl-pci` на `virtio-gpu-pci` и `-display sdl,gl=off`.)*

Если же вы выбрали сложный путь и скачали весь код: установите зависимости (`x86_64-w64-mingw32-gcc`, `x86_64-w64-mingw32-g++`, `gcc`, `nasm`, `cargo` с target `x86_64-unknown-uefi`, `python3`, `xorriso`, `mtools`, `qemu-system-x86_64`), соберите и запустите командами `make build && make run` (для Qt 6 приложений дополнительно используются `./build_toolchain.sh` и `./build_qt6.sh`, цели `make qt-de` и `make de-qt-apps`), но **этот вариант может не сработать из-за разных хост систем разработчика и вашей**.

Пока что Pillarix уже умеет работу с ext4, Rust-модулями, SMP, POSIX-слоем, драйверами клавиатуры, мышки, AHCI, VirtIO GPU (VirGL), базовым Intel HDA, композитором, **AetherDE** и оболочкой на **Qt 6** (`px_compositor` / `px_shell`). Но совсем скоро будет добавлено:
1. Полноценный стек звука
2. DOOM
3. Блатные программы

Этот проект распространяется под лицензией CC BY-NC-SA 4.0
# Pillarix
