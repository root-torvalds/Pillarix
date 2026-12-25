CC  = x86_64-w64-mingw32-gcc
CXX = x86_64-w64-mingw32-g++
ASM = nasm

CFLAGS = -ffreestanding -nostdlib -mno-red-zone -fno-builtin -fno-strict-aliasing -Wall -O2 \
         -I. \
         -Iinclude \
         -Isystem

CXXFLAGS = $(CFLAGS) -fno-exceptions -fno-rtti
ASMFLAGS = -f elf64

LDFLAGS = -Wl,--subsystem,10 \
          -Wl,-entry,efi_main \
          -Wl,--dll \
          -s

# Ядро, драйверы и Rust-подсистема

RUST_LIB  = rust/target/x86_64-unknown-uefi/release/libpillarix_rs.a
RUST_SRCS = $(wildcard rust/src/*.rs) $(wildcard rust/src/*/*.rs) rust/Cargo.toml

C_SRCS = boot/bootloader.c \
         system/kernel/kernel/kernel.c \
         system/kernel/kernel/smp.c \
         system/kernel/kernel/sched.c \
         system/kernel/kernel/lib.c \
         system/kernel/alloc/allocate.c \
         system/kernel/idt/idt.c \
         system/kernel/idt/acpi.c \
         system/kernel/idt/apic.c \
         system/kernel/syscalls/gdt.c \
         system/kernel/syscalls/exec.c \
         system/drivers/fs/ahci.c \
         system/drivers/idt/keyboard.c \
         system/drivers/idt/mouse.c \
         system/drivers/idt/hda.c \
         system/drivers/virtio/virtio_pci.c \
         system/drivers/virtio/virtio_virgl.c \
         system/drivers/amdgpu/amdgpu_pci.c \
         system/drivers/amdgpu/amdgpu_ucode.c \
         system/drivers/amdgpu/amdgpu_mm.c \
         system/drivers/amdgpu/amdgpu_kmd.c \
         system/drivers/amdgpu/amdgpu_dce.c \
         system/graphic/screen.c \
         system/graphic/print.c \
         system/graphic/display_manager.c \
         system/graphic/qt.c

CXX_SRCS =
ASM_SRCS = system/kernel/idt/interrupts.asm

C_OBJS   = $(addprefix build/, $(notdir $(C_SRCS:.c=.o)))
CXX_OBJS = $(addprefix build/, $(notdir $(CXX_SRCS:.cpp=_cpp.o)))
ASM_OBJS = $(addprefix build/, $(notdir $(ASM_SRCS:.asm=.o)))
OBJS     = $(C_OBJS) $(CXX_OBJS) $(ASM_OBJS)

vpath %.c boot system system/kernel/kernel system/kernel/alloc system/kernel/idt system/kernel/syscalls system/drivers/fs system/drivers/idt system/drivers/virtio system/drivers/amdgpu system/graphic
vpath %.cpp system/drivers/virtio
vpath %.asm system/kernel/idt

all: clean build run

$(RUST_LIB): $(RUST_SRCS)
	cargo build --manifest-path rust/Cargo.toml --target x86_64-unknown-uefi --release

build: drivers | build_dir $(OBJS) $(RUST_LIB)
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

# Безопасный запуск GPU-тестов в QEMU (без отвязки единственной карты хоста!)
# По умолчанию: make run-gpu -> VirtIO GPU (virgl).
# Софтварный рендер (без GL хоста): make run-gpu VIRTIO_GL=0
# Отдельный рискованный режим VFIO (только с явным подтверждением):
#   ALLOW_SINGLE_GPU_VFIO=1 make run-gpu-vfio
GPU_PCI    ?= $(shell lspci -Dn 2>/dev/null | awk '$$2 ~ /^030[02]:/ && $$3 ~ /^1002:/ {print $$1; exit}')
GPU_AUDIO  ?=
GPU_ROM    ?=
GPU_RAM    ?= 2048M
GPU_TIMEOUT ?= 60
VIRTIO_GL  ?= 1
ALLOW_SINGLE_GPU_VFIO ?= 0
EVDEV_MOUSE ?=
EVDEV_KBD ?=

run-gpu:
ifeq ($(VIRTIO_GL),1)
	@echo "[QEMU] Безопасный режим: VirtIO GPU (virgl, OpenGL). Хост GPU не отвязывается."
	qemu-system-x86_64 \
		-machine q35,accel=kvm \
		-cpu host \
		-smp 6 \
		-bios ./OVMF.fd \
		-m $(GPU_RAM) \
		-vga none \
		-device virtio-gpu-gl-pci,xres=1920,yres=1080 \
		-display sdl,gl=on \
		-net none \
		-serial stdio \
		-cdrom pillarix.iso \
		-drive id=ahcidisk,file=disk.img,if=none,format=raw,cache=writethrough \
		-device ahci,id=ahci \
		-device ide-hd,drive=ahcidisk,bus=ahci.0 \
		-d int,cpu_reset \
		-D qemu.log
else
	@echo "[QEMU] Безопасный режим: VirtIO GPU (софтварный рендер, gl=off)."
	qemu-system-x86_64 \
		-machine q35,accel=kvm \
		-cpu host \
		-smp 6 \
		-bios ./OVMF.fd \
		-m $(GPU_RAM) \
		-vga none \
		-device virtio-gpu-pci,xres=1920,yres=1080 \
		-display sdl,gl=off \
		-net none \
		-serial stdio \
		-cdrom pillarix.iso \
		-drive id=ahcidisk,file=disk.img,if=none,format=raw,cache=writethrough \
		-device ahci,id=ahci \
		-device ide-hd,drive=ahcidisk,bus=ahci.0 \
		-d int,cpu_reset \
		-D qemu.log
endif

run-gpu-vfio:
	@sudo ALLOW_SINGLE_GPU_VFIO=$(ALLOW_SINGLE_GPU_VFIO) EVDEV_MOUSE="$(EVDEV_MOUSE)" EVDEV_KBD="$(EVDEV_KBD)" bash utils/single_gpu_passthrough.sh "$(GPU_PCI)" "$(GPU_AUDIO)" "$(GPU_ROM)" "$(GPU_RAM)" "pillarix.iso" "disk.img" "./OVMF.fd" "$(GPU_TIMEOUT)"

# Пространство пользователя (freestanding PLX и AetherDE)

APP  ?= app
DEST ?= /$(APP)

USER_CFLAGS = -ffreestanding -nostdlib -mno-red-zone -fPIE -fvisibility=hidden -Os \
              -fno-asynchronous-unwind-tables -I. -Iinclude -Iuser


USER_DRIVERS = ide_drv virtio_drv mkfs_ext4

build/%.plx: user/drivers/%.c | build_dir
	nasm -f elf64 user/crt0.asm -o build/crt0.o
	gcc $(USER_CFLAGS) -Iuser/drivers -c $< -o build/$*.o
	ld -z max-page-size=0x10 -T user/user.ld -o build/$*.elf build/crt0.o build/$*.o
	objcopy -O binary build/$*.elf $@

drivers: | build_dir $(patsubst %,build/%.plx,$(USER_DRIVERS))
	python3 utils/gen_builtin_drivers.py
	if [ -f disk.img ] && [ -x ./utils/put_plx ]; then \
		for drv in $(USER_DRIVERS); do ./utils/put_plx disk.img build/$${drv}.plx /drivers/$${drv}; done; \
		./utils/put_plx disk.img build/mkfs_ext4.plx /apps/core/mkfs.ext4; \
	fi

app: | build_dir
	nasm -f elf64 user/crt0.asm -o build/crt0.o
	gcc $(USER_CFLAGS) -c user/$(APP).c -o build/$(APP).o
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
          user/de/de_apps.c \
          user/de/de_login.c

DE_OBJS   = $(patsubst user/de/%.c,build/de_%.o,$(DE_SRCS))
DE_APPS   = mon settings about
DE_CFLAGS = $(USER_CFLAGS) -Iuser/de

build/de_%.o: user/de/%.c | build_dir
	gcc $(DE_CFLAGS) -c $< -o $@

build/de_app_%.o: user/de/apps/app_%.c | build_dir
	gcc $(DE_CFLAGS) -Iuser/de/apps -c $< -o $@

FILES_SRCS = $(wildcard user/de/apps/files/*.c)
FILES_OBJS = $(patsubst user/de/apps/files/%.c,build/files_%.o,$(FILES_SRCS))

build/files_%.o: user/de/apps/files/%.c | build_dir
	gcc $(DE_CFLAGS) -Iuser/de/apps -Iuser/de/apps/files -c $< -o $@

build/de_files.plx: $(FILES_OBJS) | build_dir
	nasm -f elf64 user/crt0.asm -o build/crt0.o
	ld -z max-page-size=0x10 -T user/user.ld -o build/de_files.elf build/crt0.o $(FILES_OBJS)
	objcopy -O binary build/de_files.elf $@

build/de_%.plx: build/de_app_%.o | build_dir
	nasm -f elf64 user/crt0.asm -o build/crt0.o
	ld -z max-page-size=0x10 -T user/user.ld -o build/de_$*.elf build/crt0.o $<
	objcopy -O binary build/de_$*.elf $@

de: icons bar | build_dir $(DE_OBJS) $(patsubst %,build/de_%.plx,$(DE_APPS))
	nasm -f elf64 user/crt0.asm -o build/crt0.o
	ld -z max-page-size=0x10 -T user/user.ld -o build/de.elf build/crt0.o $(DE_OBJS)
	objcopy -O binary build/de.elf build/de.plx
	./utils/put_plx disk.img build/de.plx /de
	for f in config/apps/*.desktop; do ./utils/put_plx disk.img "$$f" "/config/apps/$$(basename $$f)"; done
	for app in $(DE_APPS); do \
		./utils/put_plx disk.img build/de_$${app}.plx /apps/GUI/de_$${app}; \
	done

clean:
	rm -f BOOTX64.EFI pillarix.iso
	rm -rf iso_root build
	cargo clean --manifest-path rust/Cargo.toml

# Пространство пользователя (musl C++17 и Qt 6)

MUSL_PREFIX   ?= /opt/pillarix-musl
MUSL_CC        = $(MUSL_PREFIX)/bin/x86_64-linux-musl-gcc
MUSL_CXX       = $(MUSL_PREFIX)/bin/x86_64-linux-musl-g++
MUSL_CXXFLAGS  = -std=c++17 -O2 -pthread
MUSL_LDFLAGS   = -static -pthread -s

CPP_APP  ?= test_cpp_runtime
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

ifneq ($(wildcard /opt/pillarix-qt6-shared/lib/libQt6Widgets.so.6),)
SHARED_QT ?= 1
else
SHARED_QT ?= 0
endif

ifeq ($(SHARED_QT),1)
QT6_PREFIX ?= /opt/pillarix-qt6-shared
QT_CMAKE_EXTRA = -DPILLARIX_SHARED=ON
else
QT6_PREFIX ?= /opt/pillarix-qt6
QT_CMAKE_EXTRA = -DPILLARIX_SHARED=OFF
endif

install-libs:
	@mkdir -p build/shared_libs
	@printf "/lib\n/usr/lib\n" > build/ld-musl-x86_64.path
	./utils/put_plx disk.img build/ld-musl-x86_64.path /etc/ld-musl-x86_64.path
	@if [ -f "$(MUSL_PREFIX)/x86_64-linux-musl/lib/libc.so" ]; then \
		./utils/put_plx disk.img "$(MUSL_PREFIX)/x86_64-linux-musl/lib/libc.so" /lib/ld-musl-x86_64.so.1; \
		./utils/put_plx disk.img "$(MUSL_PREFIX)/x86_64-linux-musl/lib/libc.so" /lib/libc.so; \
	fi
	@for d in "$(MUSL_PREFIX)/x86_64-linux-musl/lib" "$(MUSL_PREFIX)/x86_64-linux-musl/lib64"; do \
		for f in libstdc++.so.6 libgcc_s.so.1; do \
			if [ -f "$$d/$$f" ]; then \
				cp -L "$$d/$$f" "build/shared_libs/$$f"; \
				$(MUSL_PREFIX)/bin/x86_64-linux-musl-strip --strip-unneeded "build/shared_libs/$$f" 2>/dev/null || true; \
				./utils/put_plx disk.img "build/shared_libs/$$f" /lib/$$f; \
			fi; \
		done; \
	done
	@for f in libQt6Core.so.6 libQt6Gui.so.6 libQt6Widgets.so.6; do \
		if [ -f "$(QT6_PREFIX)/lib/$$f" ]; then \
			cp -L "$(QT6_PREFIX)/lib/$$f" "build/shared_libs/$$f"; \
			$(MUSL_PREFIX)/bin/x86_64-linux-musl-strip --strip-unneeded "build/shared_libs/$$f" 2>/dev/null || true; \
			./utils/put_plx disk.img "build/shared_libs/$$f" /lib/$$f; \
		else \
			echo "WARNING: $(QT6_PREFIX)/lib/$$f not found (run QT6_SHARED=1 ./build_qt6.sh)"; \
		fi; \
	done

qt-test: | build_dir
	$(QT6_PREFIX)/bin/qt-cmake -S user/qt_test -B build/qt_test -G Ninja -DCMAKE_BUILD_TYPE=Release $(QT_CMAKE_EXTRA)
	cmake --build build/qt_test --parallel
	./utils/put_plx disk.img build/qt_test/test_qt_core /test_qt_core

qt-widgets-test: | build_dir
	$(QT6_PREFIX)/bin/qt-cmake -S user/qt_widgets_test -B build/qt_widgets_test -G Ninja -DCMAKE_BUILD_TYPE=Release $(QT_CMAKE_EXTRA)
	cmake --build build/qt_widgets_test --parallel
	./utils/put_plx disk.img build/qt_widgets_test/test_qt_widgets /test_qt_widgets

px-compositor: | build_dir
	$(QT6_PREFIX)/bin/qt-cmake -S user/px_compositor -B build/px_compositor -G Ninja -DCMAKE_BUILD_TYPE=Release $(QT_CMAKE_EXTRA)
	cmake --build build/px_compositor --parallel
	./utils/put_plx disk.img build/px_compositor/px_compositor /px_compositor

px-shell: | build_dir
	$(QT6_PREFIX)/bin/qt-cmake -S user/px_shell -B build/px_shell -G Ninja -DCMAKE_BUILD_TYPE=Release $(QT_CMAKE_EXTRA)
	cmake --build build/px_shell --parallel
	./utils/put_plx disk.img build/px_shell/pillarix_shell /pillarix_shell

qt-de: install-libs px-compositor px-shell
	./utils/put_plx disk.img config/autostart.sh /config/autostart.sh

pillarix-shell: | build_dir
	$(QT6_PREFIX)/bin/qt-cmake -S user/pillarix_shell -B build/pillarix_shell -G Ninja -DCMAKE_BUILD_TYPE=Release $(QT_CMAKE_EXTRA)
	cmake --build build/pillarix_shell --parallel
	./utils/put_plx disk.img build/pillarix_shell/pillarix_shell /pillarix_shell

de-term: | build_dir
	$(QT6_PREFIX)/bin/qt-cmake -S user/de_term_qt -B build/de_term_qt -G Ninja -DCMAKE_BUILD_TYPE=Release $(QT_CMAKE_EXTRA)
	cmake --build build/de_term_qt --parallel
	./utils/put_plx disk.img build/de_term_qt/de_term /apps/GUI/de_term

de-files: | build_dir
	$(QT6_PREFIX)/bin/qt-cmake -S user/de_files_qt -B build/de_files_qt -G Ninja -DCMAKE_BUILD_TYPE=Release $(QT_CMAKE_EXTRA)
	cmake --build build/de_files_qt --parallel
	./utils/put_plx disk.img build/de_files_qt/de_files /apps/GUI/de_files

de-qt-apps: de-term de-files | build_dir
	$(QT6_PREFIX)/bin/qt-cmake -S user/de_qt_apps -B build/de_qt_apps -G Ninja -DCMAKE_BUILD_TYPE=Release $(QT_CMAKE_EXTRA)
	cmake --build build/de_qt_apps --parallel
	./utils/put_plx disk.img build/de_qt_apps/de_qt_apps /apps/GUI/de_qt_apps

qtest: | build_dir
	$(QT6_PREFIX)/bin/qt-cmake -S user/qtest -B build/qtest -G Ninja -DCMAKE_BUILD_TYPE=Release $(QT_CMAKE_EXTRA)
	cmake --build build/qtest --parallel
	./utils/put_plx disk.img build/qtest/qtest /apps/GUI/qtest

.PHONY: all build run run-gpu run-gpu-vfio clean build_dir drivers app de icons bar cpp-app cpp-test phase2-test \
        install-libs qt-test qt-widgets-test pillarix-shell px-compositor px-shell qt-de de-term de-files de-qt-apps qtest

.PHONY: uapi-check
uapi-check:
	bash tests/check_uapi_abi.sh
