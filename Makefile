CC = x86_64-w64-mingw32-gcc
CXX = x86_64-w64-mingw32-g++
ASM = nasm

CFLAGS = -ffreestanding -nostdlib -mno-red-zone -fno-builtin -fno-strict-aliasing -Wall -O2 \
         -I. \
         -Isystem

CXXFLAGS = $(CFLAGS) -fno-exceptions -fno-rtti
ASMFLAGS = -f elf64

LDFLAGS = -Wl,--subsystem,10 \
          -Wl,-entry,efi_main \
          -Wl,--dll \
          -s

RUST_LIB = rust/target/x86_64-unknown-uefi/release/libpillarix_rs.a

C_SRCS = boot/bootloader.c \
         system/kernel/kernel/kernel.c \
         system/kernel/kernel/smp.c \
         system/kernel/kernel/sched.c \
         system/graphic/screen.c \
         system/kernel/idt/idt.c \
         system/drivers/idt/keyboard.c \
         system/drivers/idt/mouse.c \
         system/kernel/kernel/lib.c \
         system/kernel/idt/ahci.c \
         system/graphic/print.c \
         system/kernel/alloc/allocate.c \
         system/drivers/virtio/virtio_pci.c \
         system/drivers/virtio/virtio_gpu.c \
         system/drivers/virtio/virtio_gpu_proto.c \
         system/kernel/idt/acpi.c \
         system/kernel/idt/apic.c \
         system/drivers/idt/hda.c \
         system/graphic/display_manager.c \
         system/kernel/syscalls/gdt.c \
         system/kernel/syscalls/exec.c \
         system/graphic/qt.c

CXX_SRCS = system/drivers/virtio/virtio_gpu_cmd.cpp
ASM_SRCS = system/kernel/idt/interrupts.asm

C_OBJS = $(addprefix build/, $(notdir $(C_SRCS:.c=.o)))
ASM_OBJS = $(addprefix build/, $(notdir $(ASM_SRCS:.asm=.o)))
CXX_OBJS = $(addprefix build/, $(notdir $(CXX_SRCS:.cpp=_cpp.o)))

OBJS = $(C_OBJS) $(CXX_OBJS) $(ASM_OBJS)

vpath %.c boot system system/kernel/kernel system/graphic system/kernel/idt system/drivers/idt system/kernel/alloc system/drivers/fs system/drivers/virtio system/kernel/syscalls
vpath %.cpp system/drivers/idt system/drivers/virtio
vpath %.asm system/kernel/idt

all: clean build run

RUST_SRCS = $(wildcard rust/src/*.rs) $(wildcard rust/src/*/*.rs) rust/Cargo.toml

$(RUST_LIB): $(RUST_SRCS)
	cargo build --manifest-path rust/Cargo.toml --target x86_64-unknown-uefi --release

build: | build_dir $(OBJS) $(RUST_LIB)
	$(CXX) $(CXXFLAGS) $(LDFLAGS) -o BOOTX64.EFI $(OBJS) $(RUST_LIB)

	mkdir -p iso_root/EFI/BOOT
	cp BOOTX64.EFI iso_root/EFI/BOOT/BOOTX64.EFI
	echo "FS0:\\EFI\\BOOT\\BOOTX64.EFI" > iso_root/startup.nsh

	dd if=/dev/zero of=iso_root/efiboot.img bs=1M count=64
	mformat -i iso_root/efiboot.img -F -F -c 1 -v "EFI_BOOT" ::
	mmd -i iso_root/efiboot.img ::/EFI
	mmd -i iso_root/efiboot.img ::/EFI/BOOT
	mcopy -i iso_root/efiboot.img BOOTX64.EFI ::/EFI/BOOT/BOOTX64.EFI

	xorriso -as mkisofs -R -f -e efiboot.img -no-emul-boot -o pillarix.iso iso_root

build/%.o: %.c | build_dir
	$(CC) $(CFLAGS) -c $< -o $@

build/%_cpp.o: %.cpp | build_dir
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/%.o: %.asm | build_dir
	$(ASM) $(ASMFLAGS) $< -o $@

build_dir:
	mkdir -p build

run:
	qemu-system-x86_64 \
		-machine q35 \
		-smp 6 \
		-enable-kvm \
		-bios ./OVMF.fd \
		-m 512M \
		-vga virtio \
		-global virtio-gpu-pci.xres=1920 \
		-global virtio-gpu-pci.yres=1080 \
		-display sdl \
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
		-D qemu.log \
		-no-reboot \
		-no-shutdown

APP ?= app
DEST ?= /$(APP)

app: | build_dir
	nasm -f elf64 user/crt0.asm -o build/crt0.o
	gcc -ffreestanding -nostdlib -mno-red-zone -fPIE -fvisibility=hidden -Os -fno-asynchronous-unwind-tables -I. -Iuser -c user/$(APP).c -o build/$(APP).o
	ld -z max-page-size=0x10 -T user/user.ld -o build/$(APP).elf build/crt0.o build/$(APP).o
	objcopy -O binary build/$(APP).elf build/$(APP).plx
	./utils/put_plx disk.img build/$(APP).plx $(DEST)

icons: | build_dir
	python3 utils/gen_icons.py
	for f in build/icons/*.bin; do \
		./utils/put_plx disk.img "$$f" "system/bin/$$(basename $$f)"; \
	done

bar: | build_dir
	for f in config/bar/*; do \
		if [ -f "$$f" ]; then ./utils/put_plx disk.img "$$f" "config/bar/$$(basename $$f)"; fi; \
	done

DE_SRCS = user/de/main.c \
          user/de/de_gfx.c \
          user/de/de_wm.c \
          user/de/de_panel.c \
          user/de/de_dock.c \
          user/de/de_launcher.c \
          user/de/de_apps.c

DE_OBJS = $(patsubst user/de/%.c,build/de_%.o,$(DE_SRCS))
DE_CFLAGS = -ffreestanding -nostdlib -mno-red-zone -fPIE -fvisibility=hidden -Os -fno-asynchronous-unwind-tables -I. -Iuser -Iuser/de

build/de_%.o: user/de/%.c | build_dir
	gcc $(DE_CFLAGS) -c $< -o $@

build/de_app_%.o: user/de/apps/app_%.c | build_dir
	gcc $(DE_CFLAGS) -Iuser/de/apps -c $< -o $@

de: icons bar | build_dir $(DE_OBJS) build/de_app_files.o build/de_app_mon.o build/de_app_settings.o build/de_app_about.o
	nasm -f elf64 user/crt0.asm -o build/crt0.o
	ld -z max-page-size=0x10 -T user/user.ld -o build/de.elf build/crt0.o $(DE_OBJS)
	objcopy -O binary build/de.elf build/de.plx
	./utils/put_plx disk.img build/de.plx /de
	for f in config/apps/*.desktop; do ./utils/put_plx disk.img "$$f" "/config/apps/$$(basename $$f)"; done

	ld -z max-page-size=0x10 -T user/user.ld -o build/de_files.elf build/crt0.o build/de_app_files.o
	objcopy -O binary build/de_files.elf build/de_files.plx
	./utils/put_plx disk.img build/de_files.plx /apps/GUI/de_files

	ld -z max-page-size=0x10 -T user/user.ld -o build/de_mon.elf build/crt0.o build/de_app_mon.o
	objcopy -O binary build/de_mon.elf build/de_mon.plx
	./utils/put_plx disk.img build/de_mon.plx /apps/GUI/de_mon

	ld -z max-page-size=0x10 -T user/user.ld -o build/de_settings.elf build/crt0.o build/de_app_settings.o
	objcopy -O binary build/de_settings.elf build/de_settings.plx
	./utils/put_plx disk.img build/de_settings.plx /apps/GUI/de_settings

	ld -z max-page-size=0x10 -T user/user.ld -o build/de_about.elf build/crt0.o build/de_app_about.o
	objcopy -O binary build/de_about.elf build/de_about.plx
	./utils/put_plx disk.img build/de_about.plx /apps/GUI/de_about

clean:
	rm -f BOOTX64.EFI pillarix.iso
	rm -rf iso_root
	rm -rf build
	cargo clean --manifest-path rust/Cargo.toml


MUSL_PREFIX ?= /opt/pillarix-musl
MUSL_CC     = $(MUSL_PREFIX)/bin/x86_64-linux-musl-gcc
MUSL_CXX    = $(MUSL_PREFIX)/bin/x86_64-linux-musl-g++
MUSL_CXXFLAGS = -std=c++17 -O2 -pthread
MUSL_LDFLAGS  = -static -pthread -s

CPP_APP ?= test_cpp_runtime
CPP_DEST ?= /$(CPP_APP)

cpp-app: | build_dir
	$(MUSL_CXX) $(MUSL_CXXFLAGS) user/$(CPP_APP).cpp $(MUSL_LDFLAGS) -o build/$(CPP_APP).elf
	./utils/put_plx disk.img build/$(CPP_APP).elf $(CPP_DEST)

cpp-test: | build_dir
	$(MUSL_CXX) $(MUSL_CXXFLAGS) user/test_cpp_runtime.cpp $(MUSL_LDFLAGS) -o build/test_cpp.elf
	./utils/put_plx disk.img build/test_cpp.elf /test_cpp

phase2-test: | build_dir
	$(MUSL_CXX) $(MUSL_CXXFLAGS) user/test_phase2.cpp $(MUSL_LDFLAGS) -o build/test_phase2.elf
	./utils/put_plx disk.img build/test_phase2.elf /test_phase2


QT6_PREFIX ?= /opt/pillarix-qt6

qt-test: | build_dir
	$(QT6_PREFIX)/bin/qt-cmake -S user/qt_test -B build/qt_test -G Ninja -DCMAKE_BUILD_TYPE=Release
	cmake --build build/qt_test --parallel
	./utils/put_plx disk.img build/qt_test/test_qt_core /test_qt_core


qt-widgets-test: | build_dir
	$(QT6_PREFIX)/bin/qt-cmake -S user/qt_widgets_test -B build/qt_widgets_test -G Ninja -DCMAKE_BUILD_TYPE=Release
	cmake --build build/qt_widgets_test --parallel
	./utils/put_plx disk.img build/qt_widgets_test/test_qt_widgets /test_qt_widgets

pillarix-shell: | build_dir
	$(QT6_PREFIX)/bin/qt-cmake -S user/pillarix_shell -B build/pillarix_shell -G Ninja -DCMAKE_BUILD_TYPE=Release
	cmake --build build/pillarix_shell --parallel
	./utils/put_plx disk.img build/pillarix_shell/pillarix_shell /pillarix_shell


de-term: | build_dir
	$(QT6_PREFIX)/bin/qt-cmake -S user/de_term_qt -B build/de_term_qt -G Ninja -DCMAKE_BUILD_TYPE=Release
	cmake --build build/de_term_qt --parallel
	./utils/put_plx disk.img build/de_term_qt/de_term /apps/GUI/de_term

de-qt-apps: de-term | build_dir
	$(QT6_PREFIX)/bin/qt-cmake -S user/de_qt_apps -B build/de_qt_apps -G Ninja -DCMAKE_BUILD_TYPE=Release
	cmake --build build/de_qt_apps --parallel
	./utils/put_plx disk.img build/de_qt_apps/de_qt_apps /apps/GUI/de_qt_apps


qtest: | build_dir
	$(QT6_PREFIX)/bin/qt-cmake -S user/qtest -B build/qtest -G Ninja -DCMAKE_BUILD_TYPE=Release
	cmake --build build/qtest --parallel
	./utils/put_plx disk.img build/qtest/qtest /apps/GUI/qtest

.PHONY: all build run clean build_dir app de icons bar cpp-app cpp-test phase2-test qt-test qt-widgets-test pillarix-shell de-qt-apps qtest
