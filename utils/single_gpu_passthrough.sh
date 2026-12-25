#!/usr/bin/env bash
# Безопасный скрипт VFIO passthrough для единственной AMD GPU (в т.ч. RX 580 / Polaris).
#
# ВНИМАНИЕ: hot-unbind/rebind единственной видеокарты под живой KDE Plasma (Wayland/SDDM)
# часто приводит к SEGV в kwin_wayland и зависанию SDDM (особенно с Polaris Reset Bug).
# По умолчанию Makefile использует безопасный режим VirtIO GPU (virgl) без отвязки карты.
# Этот скрипт запускается ТОЛЬКО при явном ALLOW_SINGLE_GPU_VFIO=1.

set -Eeuo pipefail

GPU_PCI="${1:-}"
GPU_AUDIO="${2:-}"
GPU_ROM="${3:-}"
GPU_RAM="${4:-2048M}"
ISO_PATH="${5:-pillarix.iso}"
DISK_PATH="${6:-disk.img}"
OVMF_PATH="${7:-./OVMF.fd}"
GPU_TIMEOUT="${8:-60}"

LOG_FILE="${SINGLE_GPU_LOG:-$(pwd)/single_gpu_passthrough.log}"
CLEANUP_DONE=0
DM_STOPPED=0
GPU_UNBOUND=0
AUD_UNBOUND=0
VT_UNBOUND=0

log() {
    local ts
    ts="$(date '+%Y-%m-%d %H:%M:%S')"
    printf '[%s] %s\n' "$ts" "$*" >> "$LOG_FILE"
}

die() {
    log "FATAL: $*"
    printf 'Ошибка: %s (см. %s)\n' "$*" "$LOG_FILE" >&2
    exit 1
}

# Весь stdout/stderr скрипта после preflight-проверок идёт в лог-файл
# (чтобы при отвязке VT-консолей не ловить ошибки записи в TTY).

if [[ $EUID -ne 0 ]]; then
    echo "Запустите через sudo (или make run-gpu-vfio ALLOW_SINGLE_GPU_VFIO=1)." >&2
    exit 1
fi

if [[ "${ALLOW_SINGLE_GPU_VFIO:-0}" != "1" ]]; then
    cat >&2 <<'EOF'
Отказ: hot-unbind единственной видеокарты хоста небезопасен для KDE Plasma/SDDM.
Для безопасного тестирования используйте:
  make run-gpu                # VirtIO GPU (virgl)
  make run-gpu VIRTIO_GL=0    # софтварный рендер VirtIO GPU

Если вы действительно хотите рискнуть с VFIO-пробросом RX 580:
  ALLOW_SINGLE_GPU_VFIO=1 make run-gpu-vfio
(рекомендуется запускать из TTY / SSH, а не из графической сессии Plasma,
и иметь установленный модуль vendor-reset для RX 580).
EOF
    exit 1
fi

: > "$LOG_FILE"
log "=== Старт single_gpu_passthrough.sh ==="

# 1. Проверка, что нет уже зависших процессов QEMU
if pgrep -x qemu-system-x86_64 >/dev/null 2>&1; then
    die "Найден уже работающий/зависший процесс qemu-system-x86_64. Завершите его перед запуском."
fi

# 2. Поиск GPU
if [[ -z "$GPU_PCI" ]]; then
    GPU_PCI="$(lspci -Dn 2>/dev/null | awk '$2 ~ /^030[02]:/ && $3 ~ /^1002:/ {print $1; exit}')"
fi
[[ -n "$GPU_PCI" ]] || die "AMD GPU (1002:xxxx) не найден."
[[ "$GPU_PCI" == *:*:*.* ]] || GPU_PCI="0000:$GPU_PCI"
[[ -e "/sys/bus/pci/devices/${GPU_PCI}" ]] || die "PCI-устройство ${GPU_PCI} не существует."

# Подсчёт общего числа GPU на хосте (информативно для лога)
TOTAL_GPUS="$(lspci -Dn 2>/dev/null | awk '$2 ~ /^030[02]:/' | wc -l)"
log "Найдено видеокарт: ${TOTAL_GPUS}, целевая: ${GPU_PCI}"

if [[ -z "$GPU_AUDIO" ]]; then
    SLOT_PREFIX="${GPU_PCI%.*}"
    if [[ -e "/sys/bus/pci/devices/${SLOT_PREFIX}.1" ]]; then
        GPU_AUDIO="${SLOT_PREFIX}.1"
    fi
elif [[ "$GPU_AUDIO" != *:*:*.* ]]; then
    GPU_AUDIO="0000:$GPU_AUDIO"
fi

ORIG_GPU_DRV="$(readlink -f "/sys/bus/pci/devices/${GPU_PCI}/driver" 2>/dev/null | xargs -r basename || echo "")"
ORIG_AUD_DRV=""
if [[ -n "$GPU_AUDIO" ]]; then
    ORIG_AUD_DRV="$(readlink -f "/sys/bus/pci/devices/${GPU_AUDIO}/driver" 2>/dev/null | xargs -r basename || echo "")"
fi
log "Исходный драйвер GPU=${ORIG_GPU_DRV:-none}, Audio=${ORIG_AUD_DRV:-none}"

DM_SERVICE=""
for svc in sddm gdm gdm3 lightdm ly greetd; do
    if systemctl is-active --quiet "$svc" 2>/dev/null; then
        DM_SERVICE="$svc"
        break
    fi
done
log "Активный Display Manager: ${DM_SERVICE:-none}"

VTCONSOLES=()
for vt in /sys/class/vtconsole/vtcon*; do
    [[ -e "$vt/bind" ]] && VTCONSOLES+=("$vt/bind")
done

wait_for_drm_nodes() {
    local waited=0
    local max_wait=15
    while [[ "$waited" -lt "$max_wait" ]]; do
        if compgen -G "/dev/dri/card*" >/dev/null 2>&1 && compgen -G "/dev/dri/renderD*" >/dev/null 2>&1; then
            log "DRM-ноды готовы (${waited}s): $(ls /dev/dri/card* /dev/dri/renderD* 2>/dev/null | tr '\n' ' ')"
            return 0
        fi
        sleep 1
        waited=$((waited + 1))
    done
    log "WARNING: /dev/dri/card* или /dev/dri/renderD* не появились за ${max_wait}s!"
    return 1
}

wait_dri_free() {
    local waited=0
    local max_wait=10
    while [[ "$waited" -lt "$max_wait" ]]; do
        if command -v fuser >/dev/null 2>&1; then
            if ! fuser /dev/dri/card* /dev/dri/renderD* >/dev/null 2>&1; then
                log "DRM-устройства освобождены (${waited}s)."
                return 0
            fi
        else
            if ! pgrep -x kwin_wayland >/dev/null 2>&1 && ! pgrep -x Xorg >/dev/null 2>&1; then
                log "Процессы композитора завершены (${waited}s)."
                return 0
            fi
        fi
        sleep 1
        waited=$((waited + 1))
    done
    log "WARNING: /dev/dri/* всё ещё заняты спустя ${max_wait}s!"
    if command -v fuser >/dev/null 2>&1; then
        fuser -v /dev/dri/card* /dev/dri/renderD* >> "$LOG_FILE" 2>&1 || true
    fi
    return 1
}

cleanup() {
    local rc=$?
    if [[ "$CLEANUP_DONE" -eq 1 ]]; then
        return
    fi
    CLEANUP_DONE=1
    set +e
    trap - EXIT INT TERM HUP ERR

    log "=== Начало cleanup() (rc=${rc}) ==="

    # 1. Гарантируем, что QEMU точно завершён
    if pgrep -x qemu-system-x86_64 >/dev/null 2>&1; then
        log "Останавливаю оставшийся qemu-system-x86_64 (SIGTERM -> SIGKILL)..."
        pkill -TERM -x qemu-system-x86_64 >> "$LOG_FILE" 2>&1 || true
        sleep 2
        pkill -KILL -x qemu-system-x86_64 >> "$LOG_FILE" 2>&1 || true
    fi

    # 2. Возвращаем аудио и GPU из vfio-pci обратно на драйвер хоста
    if [[ "$AUD_UNBOUND" -eq 1 && -n "$GPU_AUDIO" ]]; then
        log "Возвращаю Audio ${GPU_AUDIO}..."
        echo "$GPU_AUDIO" > "/sys/bus/pci/devices/${GPU_AUDIO}/driver/unbind" 2>> "$LOG_FILE" || true
        echo "" > "/sys/bus/pci/devices/${GPU_AUDIO}/driver_override" 2>> "$LOG_FILE" || true
    fi

    if [[ "$GPU_UNBOUND" -eq 1 ]]; then
        log "Возвращаю GPU ${GPU_PCI}..."
        echo "$GPU_PCI" > "/sys/bus/pci/devices/${GPU_PCI}/driver/unbind" 2>> "$LOG_FILE" || true
        echo "" > "/sys/bus/pci/devices/${GPU_PCI}/driver_override" 2>> "$LOG_FILE" || true
    fi

    if [[ "$GPU_UNBOUND" -eq 1 || "$AUD_UNBOUND" -eq 1 ]]; then
        sleep 1
        modprobe -r vfio_pci vfio_iommu_type1 vfio >> "$LOG_FILE" 2>&1 || true

        local target_gpu_drv="${ORIG_GPU_DRV:-amdgpu}"
        [[ "$target_gpu_drv" == "vfio-pci" ]] && target_gpu_drv="amdgpu"
        log "Загрузка драйвера GPU: ${target_gpu_drv}"
        modprobe "$target_gpu_drv" >> "$LOG_FILE" 2>&1 || true
        echo "$GPU_PCI" > "/sys/bus/pci/drivers/${target_gpu_drv}/bind" 2>> "$LOG_FILE" || \
            echo "$GPU_PCI" > /sys/bus/pci/drivers_probe 2>> "$LOG_FILE" || true

        if [[ -n "$GPU_AUDIO" ]]; then
            local target_aud_drv="${ORIG_AUD_DRV:-snd_hda_intel}"
            [[ "$target_aud_drv" == "vfio-pci" ]] && target_aud_drv="snd_hda_intel"
            modprobe "$target_aud_drv" >> "$LOG_FILE" 2>&1 || true
            echo "$GPU_AUDIO" > "/sys/bus/pci/drivers/${target_aud_drv}/bind" 2>> "$LOG_FILE" || \
                echo "$GPU_AUDIO" > /sys/bus/pci/drivers_probe 2>> "$LOG_FILE" || true
        fi

        # Ждём реального появления /dev/dri/card* и /dev/dri/renderD*
        if ! wait_for_drm_nodes; then
            log "ОШИБКА: amdgpu не поднял DRM-ноды (возможен Polaris/RX 580 Reset Bug). SDDM НЕ перезапускаю во избежание зависания."
            for vt in "${VTCONSOLES[@]}"; do echo 1 > "$vt" 2>/dev/null || true; done
            log "=== cleanup() завершён с предупреждением (перезагрузите хост, если экран чёрный) ==="
            return
        fi
    fi

    # 3. Возвращаем VT-консоли
    if [[ "$VT_UNBOUND" -eq 1 ]]; then
        for vt in "${VTCONSOLES[@]}"; do
            echo 1 > "$vt" 2>> "$LOG_FILE" || true
        done
    fi

    # 4. Безопасный откат Display Manager С ТАЙМ-АУТОМ
    if [[ "$DM_STOPPED" -eq 1 && -n "$DM_SERVICE" ]]; then
        log "Перезапуск ${DM_SERVICE} с тайм-аутом 20s..."
        if timeout --signal=TERM --kill-after=5 20s systemctl restart "$DM_SERVICE" >> "$LOG_FILE" 2>&1; then
            log "${DM_SERVICE} успешно перезапущен."
        else
            log "WARNING: тайм-аут или ошибка при перезапуске ${DM_SERVICE} (код=$?)."
            log "Попробуйте вручную из TTY: sudo systemctl restart ${DM_SERVICE} или reboot."
        fi
    fi

    log "=== cleanup() завершён ==="
}

trap cleanup EXIT INT TERM HUP ERR

# Перенаправляем весь дальнейший вывод в лог-файл (не в экран)
exec >> "$LOG_FILE" 2>&1

# 3. Остановка DM и ожидание полного освобождения /dev/dri/*
if [[ -n "$DM_SERVICE" ]]; then
    log "Останавливаю ${DM_SERVICE} (тайм-аут 20s)..."
    timeout --signal=TERM --kill-after=5 20s systemctl stop "$DM_SERVICE" || die "Не удалось остановить ${DM_SERVICE}"
    DM_STOPPED=1
fi

# Если сессия KDE/kwin_wayland всё ещё не освободила GPU — НЕ рвём карту из-под неё!
if ! wait_dri_free; then
    die "DRM-устройства (/dev/dri/*) всё ещё заняты процессами сессии. Отмена unbind, чтобы не уронить kwin_wayland."
fi

# 4. Отвязка VT-консолей
VT_UNBOUND=1
for vt in "${VTCONSOLES[@]}"; do
    echo 0 > "$vt" 2>/dev/null || true
done
if [[ -e /sys/bus/platform/drivers/efi-framebuffer/unbind ]]; then
    echo efi-framebuffer.0 > /sys/bus/platform/drivers/efi-framebuffer/unbind 2>/dev/null || true
fi
sleep 1

# 5. Загрузка VFIO и перепривязка
modprobe vfio
modprobe vfio_iommu_type1
modprobe vfio_pci

if [[ -e "/sys/bus/pci/devices/${GPU_PCI}/driver/unbind" ]]; then
    echo "$GPU_PCI" > "/sys/bus/pci/devices/${GPU_PCI}/driver/unbind" || die "Не удалось отвязать GPU ${GPU_PCI}"
fi
GPU_UNBOUND=1
echo vfio-pci > "/sys/bus/pci/devices/${GPU_PCI}/driver_override"
echo "$GPU_PCI" > /sys/bus/pci/drivers_probe

if [[ -n "$GPU_AUDIO" ]]; then
    if [[ -e "/sys/bus/pci/devices/${GPU_AUDIO}/driver/unbind" ]]; then
        echo "$GPU_AUDIO" > "/sys/bus/pci/devices/${GPU_AUDIO}/driver/unbind" || true
    fi
    AUD_UNBOUND=1
    echo vfio-pci > "/sys/bus/pci/devices/${GPU_AUDIO}/driver_override"
    echo "$GPU_AUDIO" > /sys/bus/pci/drivers_probe
fi

VFIO_GPU="vfio-pci,host=${GPU_PCI},bus=gpu_port,addr=0x0,multifunction=on,x-vga=on"
[[ -n "$GPU_ROM" ]] && VFIO_GPU="${VFIO_GPU},romfile=${GPU_ROM}"

EXTRA_AUD=()
[[ -n "$GPU_AUDIO" ]] && EXTRA_AUD=(-device "vfio-pci,host=${GPU_AUDIO},bus=gpu_port,addr=0x0.1")

# Опциональный проброс реальной мыши/клавиатуры через QEMU input-linux (evdev -> PS/2 гостя).
# USB-контроллер хоста НЕ отвязывается; при завершении QEMU (или нажатии обоих Ctrl) ввод возвращается хосту.
EXTRA_INPUT=()
EVDEV_MOUSE_LIST=()
EVDEV_KBD_PATH="${EVDEV_KBD:-}"

if [[ -n "${EVDEV_MOUSE:-}" ]]; then
    IFS=':' read -r -a _raw_mice <<< "$EVDEV_MOUSE"
    for dev in "${_raw_mice[@]}"; do
        [[ -n "$dev" ]] && EVDEV_MOUSE_LIST+=("$(readlink -f "$dev" 2>/dev/null || echo "$dev")")
    done
else
    # Пробрасываем ВСЕ найденные мыши (без дубликатов по realpath)
    declare -A _seen_mice=()
    for dev in /dev/input/by-id/*-event-mouse; do
        if [[ -e "$dev" && -r "$dev" ]]; then
            real_dev="$(readlink -f "$dev")"
            if [[ -z "${_seen_mice[$real_dev]:-}" ]]; then
                _seen_mice["$real_dev"]=1
                EVDEV_MOUSE_LIST+=("$real_dev")
                log "Найдена мышь: ${dev} -> ${real_dev}"
            fi
        fi
    done
fi

_m_idx=0
for dev in "${EVDEV_MOUSE_LIST[@]}"; do
    if [[ -e "$dev" && -r "$dev" ]]; then
        log "Проброс мыши #${_m_idx} (input-linux): ${dev}"
        EXTRA_INPUT+=(-object "input-linux,id=px_mouse_${_m_idx},evdev=${dev}")
        _m_idx=$((_m_idx + 1))
    else
        log "WARNING: мышь недоступна: ${dev}"
    fi
done
if [[ "$_m_idx" -eq 0 ]]; then
    log "INFO: ни одной доступной мыши не найдено; проброс мыши пропущен."
fi

if [[ -n "$EVDEV_KBD_PATH" ]]; then
    if [[ -e "$EVDEV_KBD_PATH" && -r "$EVDEV_KBD_PATH" ]]; then
        log "Проброс клавиатуры (input-linux): ${EVDEV_KBD_PATH}"
        EXTRA_INPUT+=(-object "input-linux,id=px_kbd,evdev=${EVDEV_KBD_PATH},grab_all=on,repeat=on")
    else
        log "WARNING: EVDEV_KBD не найден или недоступен: ${EVDEV_KBD_PATH}"
    fi
fi

QEMU_CMD=(
    qemu-system-x86_64
    -machine q35,accel=kvm
    -cpu host,kvm=off
    -smp 6
    -bios "$OVMF_PATH"
    -m "$GPU_RAM"
    -vga none
    -display none
    -device pcie-root-port,id=gpu_port,slot=1,chassis=1,pref64-reserve=16G
    -device "$VFIO_GPU"
    "${EXTRA_AUD[@]}"
    "${EXTRA_INPUT[@]}"
    -net none
    -serial file:qemu_serial.log
    -cdrom "$ISO_PATH"
    -drive id=ahcidisk,file="$DISK_PATH",if=none,format=raw,cache=writethrough
    -device ahci,id=ahci
    -device ide-hd,drive=ahcidisk,bus=ahci.0
    -d int,cpu_reset
    -D qemu.log
)

log "Запуск QEMU (тайм-аут: ${GPU_TIMEOUT}s)..."
RC=0
if [[ "$GPU_TIMEOUT" =~ ^[0-9]+$ ]] && [[ "$GPU_TIMEOUT" -gt 0 ]]; then
    timeout --signal=TERM --kill-after=10 "${GPU_TIMEOUT}s" "${QEMU_CMD[@]}" || RC=$?
else
    "${QEMU_CMD[@]}" || RC=$?
fi

if [[ "$RC" -eq 124 || "$RC" -eq 137 ]]; then
    log "Тайм-аут ${GPU_TIMEOUT}s истёк — QEMU остановлен."
elif [[ "$RC" -ne 0 ]]; then
    log "QEMU завершился с кодом ${RC}."
else
    log "QEMU завершился штатно."
fi
