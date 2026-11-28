#!/usr/bin/env bash
set -euo pipefail

# Фаза 03: Статическая кросс-сборка Qt 6 (qtbase: Core, Gui, Widgets)
# для Pillarix OS под тулчейн /opt/pillarix-musl (x86_64-linux-musl).

QT_TAG="${QT_TAG:-v6.8.2}"
WORKDIR="${1:-$HOME/pillarix-toolchain/qt6-build}"
HOST_PREFIX="$WORKDIR/qt6-host"
TARGET_PREFIX="${2:-/opt/pillarix-qt6}"
JOBS="${JOBS:-$(nproc)}"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
TOOLCHAIN_FILE="$SCRIPT_DIR/pillarix-toolchain.cmake"

if [ ! -x /opt/pillarix-musl/bin/x86_64-linux-musl-g++ ]; then
    echo "Ошибка: сначала собери тулчейн /opt/pillarix-musl (Фаза 01)."
    exit 1
fi

mkdir -p "$WORKDIR"
cd "$WORKDIR"

if [ ! -d qtbase ]; then
    git clone --depth 1 --branch "$QT_TAG" https://code.qt.io/qt/qtbase.git
fi

echo "=== 1/2 Сборка хост-инструментов Qt ($QT_TAG: moc, rcc, uic) ==="
mkdir -p build-host
cd build-host
cmake ../qtbase \
    -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="$HOST_PREFIX" \
    -DQT_BUILD_EXAMPLES=OFF \
    -DQT_BUILD_TESTS=OFF \
    -DFEATURE_gui=OFF \
    -DFEATURE_widgets=OFF \
    -DFEATURE_network=OFF \
    -DFEATURE_sql=OFF \
    -DFEATURE_dbus=OFF \
    -DFEATURE_opengl=OFF \
    -DFEATURE_concurrent=OFF \
    -DFEATURE_testlib=OFF \
    -DFEATURE_printsupport=OFF
cmake --build . --parallel "$JOBS"
cmake --install .
cd "$WORKDIR"

echo "=== 2/2 Статическая кросс-сборка qtbase под Pillarix ==="
mkdir -p build-target
cd build-target
cmake ../qtbase \
    -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="$TARGET_PREFIX" \
    -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN_FILE" \
    -DQT_HOST_PATH="$HOST_PREFIX" \
    -DBUILD_SHARED_LIBS=OFF \
    -DQT_BUILD_EXAMPLES=OFF \
    -DQT_BUILD_TESTS=OFF \
    -DQT_FEATURE_freetype=ON \
    -DQT_FEATURE_system_freetype=OFF \
    -DQT_FEATURE_png=ON \
    -DQT_FEATURE_system_png=OFF \
    -DQT_FEATURE_zlib=ON \
    -DQT_FEATURE_system_zlib=OFF \
    -DQT_FEATURE_pcre2=ON \
    -DQT_FEATURE_system_pcre2=OFF \
    -DQT_FEATURE_doubleconversion=ON \
    -DQT_FEATURE_system_doubleconversion=OFF \
    -DQT_FEATURE_harfbuzz=OFF \
    -DQT_FEATURE_fontconfig=OFF \
    -DINPUT_opengl=no -DQT_FEATURE_opengl=OFF \
    -DQT_FEATURE_vulkan=OFF \
    -DQT_FEATURE_dbus=OFF \
    -DQT_FEATURE_xcb=OFF \
    -DQT_FEATURE_wayland=OFF \
    -DQT_FEATURE_icu=OFF \
    -DQT_FEATURE_openssl=OFF \
    -DQT_FEATURE_glib=OFF \
    -DQT_FEATURE_concurrent=OFF \
    -DQT_FEATURE_network=OFF \
    -DQT_FEATURE_sql=OFF \
    -DQT_FEATURE_printsupport=OFF \
    -DQT_FEATURE_testlib=OFF \
    -DQT_FEATURE_inotify=OFF \
    -DQT_FEATURE_egl=OFF \
    -DQT_FEATURE_eglfs=OFF \
    -DQT_FEATURE_kms=OFF \
    -DQT_FEATURE_gbm=OFF \
    -DQT_FEATURE_libinput=OFF \
    -DQT_FEATURE_udev=OFF \
    -DQT_FEATURE_evdev=OFF \
    -DQT_FEATURE_linuxfb=OFF \
    -DQT_FEATURE_gui=ON \
    -DQT_FEATURE_widgets=ON

cmake --build . --parallel "$JOBS"
sudo cmake --install .

echo ""
echo "Qt 6 ($QT_TAG) статически установлен в $TARGET_PREFIX"
echo "Проверь: ls $TARGET_PREFIX/lib/libQt6Core.a $TARGET_PREFIX/lib/libQt6Gui.a $TARGET_PREFIX/lib/libQt6Widgets.a"
