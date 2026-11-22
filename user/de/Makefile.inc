# Добавьте этот таргет в корневой Makefile Pillarix OS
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

de: | build_dir $(DE_OBJS) build/de_app_files.o build/de_app_mon.o build/de_app_term.o build/de_app_settings.o build/de_app_about.o
	nasm -f elf64 user/crt0.asm -o build/crt0.o
	ld -z max-page-size=0x10 -T user/user.ld -o build/de.elf build/crt0.o $(DE_OBJS)
	objcopy -O binary build/de.elf build/de.plx
	python3 utils/put_plx.py disk.img build/de.plx /de

	ld -z max-page-size=0x10 -T user/user.ld -o build/de_files.elf build/crt0.o build/de_app_files.o
	objcopy -O binary build/de_files.elf build/de_files.plx
	python3 utils/put_plx.py disk.img build/de_files.plx /de_files

	ld -z max-page-size=0x10 -T user/user.ld -o build/de_mon.elf build/crt0.o build/de_app_mon.o
	objcopy -O binary build/de_mon.elf build/de_mon.plx
	python3 utils/put_plx.py disk.img build/de_mon.plx /de_mon

	ld -z max-page-size=0x10 -T user/user.ld -o build/de_term.elf build/crt0.o build/de_app_term.o
	objcopy -O binary build/de_term.elf build/de_term.plx
	python3 utils/put_plx.py disk.img build/de_term.plx /de_term

	ld -z max-page-size=0x10 -T user/user.ld -o build/de_settings.elf build/crt0.o build/de_app_settings.o
	objcopy -O binary build/de_settings.elf build/de_settings.plx
	python3 utils/put_plx.py disk.img build/de_settings.plx /de_settings

	ld -z max-page-size=0x10 -T user/user.ld -o build/de_about.elf build/crt0.o build/de_app_about.o
	objcopy -O binary build/de_about.elf build/de_about.plx
	python3 utils/put_plx.py disk.img build/de_about.plx /de_about
