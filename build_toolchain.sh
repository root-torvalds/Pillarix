#!/usr/bin/env bash
set -euo pipefail

# Сборка статического кросс-тулчейна x86_64-linux-musl (GCC + libstdc++.a + musl libc.a)
# для ОС Pillarix (без динамического линковщика ld-musl.so).

WORKDIR="${1:-$HOME/pillarix-toolchain}"
PREFIX="${2:-/opt/pillarix-musl}"
JOBS="${JOBS:-$(nproc)}"

mkdir -p "$WORKDIR"
cd "$WORKDIR"

if [ ! -d musl-cross-make ]; then
    git clone https://github.com/richfelker/musl-cross-make.git
fi

cd musl-cross-make

cat > config.mak <<EOF
TARGET = x86_64-linux-musl
OUTPUT = $PREFIX

# Статическая сборка целевых библиотек (libc.a, libstdc++.a, libgcc.a)
GCC_CONFIG += --enable-languages=c,c++
GCC_CONFIG += --disable-nls
GCC_CONFIG += --disable-multilib
GCC_CONFIG += --disable-libmudflap
GCC_CONFIG += --disable-libsanitizer
GCC_CONFIG += --enable-threads=posix
GCC_CONFIG += --enable-tls

# Для статического Qt 6 полезно собирать с -fPIC
COMMON_CONFIG += CFLAGS="-O2 -fPIC" CXXFLAGS="-O2 -fPIC"
EOF

make -j"$JOBS"
make install

echo ""
echo "Тулчейн установлен в $PREFIX"
echo "Добавь в PATH: export PATH=\"$PREFIX/bin:\$PATH\""
echo "Проверка: x86_64-linux-musl-g++ --version"
