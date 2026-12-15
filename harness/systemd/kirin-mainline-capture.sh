#!/usr/bin/env bash
set -uo pipefail

# Runs ONLY on *-charlotte-w515x test kernels (enforced by systemd ConditionKernelVersion).
# 1. Captures comprehensive hardware & dmesg diagnostics to /var/log/kirin-mainline/
# 2. Waits 90 seconds so an operator can SSH in and `touch /run/kirin-keep`
# 3. If /run/kirin-keep is absent, disarms wdt_v500 deadman and reboots cleanly back to 5.10.

LOG_DIR="/var/log/kirin-mainline"
mkdir -p "$LOG_DIR"
STAMP="$(date -u +%Y%m%d-%H%M%S)"
LOG="${LOG_DIR}/boot-${STAMP}-$(uname -r).log"

{
    echo "============================================================"
    echo "Kirin 9000C Mainline Boot Capture — ${STAMP} UTC"
    echo "============================================================"
    echo "--- uname -a ---"
    uname -a
    echo "--- /proc/cmdline ---"
    cat /proc/cmdline
    echo "--- uptime & free ---"
    uptime
    free -h
    echo "--- lscpu ---"
    lscpu 2>&1 || true
    echo "--- cpufreq ---"
    for p in /sys/devices/system/cpu/cpufreq/policy*; do
        [ -d "$p" ] || continue
        echo "$(basename "$p"): cpus=$(cat "$p/related_cpus" 2>/dev/null) drv=$(cat "$p/scaling_driver" 2>/dev/null) cur=$(cat "$p/scaling_cur_freq" 2>/dev/null) min=$(cat "$p/cpuinfo_min_freq" 2>/dev/null) max=$(cat "$p/cpuinfo_max_freq" 2>/dev/null)"
    done
    echo "--- charlotte_deadman ---"
    cat /sys/kernel/charlotte_deadman/timeout 2>/dev/null || echo "not present"
    echo "--- lsblk ---"
    lsblk -o NAME,SIZE,TYPE,TRAN,MODEL 2>&1 || true
    echo "--- lspci -nnk ---"
    lspci -nnk 2>&1 || true
    echo "--- lsusb -t ---"
    lsusb -t 2>&1 || true
    echo "--- ip addr ---"
    ip -br addr 2>&1 || true
    echo "--- /dev/dri & /dev/hvgr* & /dev/fb* ---"
    ls -la /dev/dri /dev/hvgr* /dev/fb* 2>&1 || true
    for c in /sys/class/drm/card*-*; do
        [ -d "$c" ] && echo "$(basename "$c"): status=$(cat "$c/status" 2>/dev/null) modes=$(tr '\n' ' ' < "$c/modes" 2>/dev/null)"
    done
    if [[ -r /sys/devices/platform/e8800000.dpu/hw_state ]]; then
        echo "--- hisi-dpu hw_state ---"
        cat /sys/devices/platform/e8800000.dpu/hw_state 2>&1 || true
    fi
    if [[ -e /dev/dri/renderD128 ]] && command -v python3 >/dev/null 2>&1; then
        echo "--- hisi-dpu GEM_CREATE & PRIME dma-buf test ---"
        python3 - <<'PYEOF' 2>&1 || true
import fcntl, os, struct
fd = os.open("/dev/dri/renderD128", os.O_RDWR)
# DRM_IOCTL_VERSION = 0xc0406400
# DRM_IOCTL_HISI_GEM_CREATE = 0xc0106440 (u64 size, u32 flags, u32 handle)
buf = bytearray(struct.pack("<QII", 1920 * 1080 * 4, 0, 0))
fcntl.ioctl(fd, 0xc0106440, buf)
size, flags, handle = struct.unpack("<QII", buf)
# DRM_IOCTL_PRIME_HANDLE_TO_FD = 0xc00c642d (u32 handle, u32 flags, s32 fd)
pbuf = bytearray(struct.pack("<IIi", handle, 0x2, -1))
fcntl.ioctl(fd, 0xc00c642d, pbuf)
_, _, dmabuf_fd = struct.unpack("<IIi", pbuf)
print(f"HISI_GEM_CREATE ok: size={size} handle={handle} dmabuf_fd={dmabuf_fd}")
if dmabuf_fd >= 0:
    os.close(dmabuf_fd)
os.close(fd)
PYEOF
    fi
    echo "--- /proc/asound/cards ---"
    cat /proc/asound/cards 2>&1 || true
    echo "--- thermal ---"
    for t in /sys/class/thermal/thermal_zone*; do
        [ -d "$t" ] && echo "$(basename "$t"): $(cat "$t/type" 2>/dev/null) = $(cat "$t/temp" 2>/dev/null)"
    done
    echo "--- hwmon ---"
    for h in /sys/class/hwmon/hwmon*; do
        [ -d "$h" ] || continue
        echo "$(basename "$h"): name=$(cat "$h/name" 2>/dev/null)"
        for f in "$h"/*_input "$h"/*_label; do
            [ -r "$f" ] && echo "  $(basename "$f") = $(cat "$f" 2>/dev/null)"
        done
    done
    echo "--- rtc ---"
    for r in /sys/class/rtc/rtc*; do
        [ -d "$r" ] && echo "$(basename "$r"): name=$(cat "$r/name" 2>/dev/null) date=$(cat "$r/date" 2>/dev/null) time=$(cat "$r/time" 2>/dev/null)"
    done
    echo "--- gpiochips ---"
    ls -la /dev/gpiochip* 2>&1 || true
    for g in /sys/bus/gpio/devices/gpiochip*; do
        [ -e "$g" ] && echo "$(basename "$g"): dev=$(readlink -f "$g/of_node" 2>/dev/null || basename "$(readlink -f "$g")")"
    done
    echo "--- regulators ---"
    for r in /sys/class/regulator/regulator.*; do
        [ -d "$r" ] && echo "$(basename "$r"): name=$(cat "$r/name" 2>/dev/null) state=$(cat "$r/state" 2>/dev/null) users=$(cat "$r/num_users" 2>/dev/null)"
    done
    echo "--- i2c buses & safe probe (3, 4, 7) ---"
    i2cdetect -l 2>&1 || true
    for bus in 3 4 7; do
        if [ -e "/dev/i2c-${bus}" ]; then
            echo "  [i2c-${bus}]"
            i2cdetect -y -r "$bus" 2>&1 || true
        fi
    done
    echo "--- dmesg ---"
    dmesg
} > "$LOG" 2>&1

ln -sf "$(basename "$LOG")" "${LOG_DIR}/latest.log"
sync

# Safe post-sync FF-A IP regulator toggle test (g3d + asp)
if [[ -r /sys/devices/platform/charlotte-ip-regulators/self_test ]]; then
    {
        echo "--- charlotte-ip-regulators self_test ---"
        cat /sys/devices/platform/charlotte-ip-regulators/self_test 2>&1 || true
    } >> "$LOG" 2>&1
    sync
fi

# Staged post-sync DPU v700 hardware MMIO probe (flush+sync before & after each stage!)
if [[ -w /sys/devices/platform/e8800000.dpu/probe_stage ]]; then
    for stage in dsi0 glb0 dmc0 dm0 irq; do
        echo "--- DPU probe_stage: ${stage} (starting) ---" >> "$LOG"
        sync
        echo "$stage" > /sys/devices/platform/e8800000.dpu/probe_stage 2>> "$LOG" || true
        {
            echo "--- DPU probe_stage: ${stage} (done) ---"
            cat /sys/devices/platform/e8800000.dpu/hw_state 2>&1 || true
            dmesg | grep -i "charlotte-dpu\|hisi-dpu" | tail -n 10
        } >> "$LOG" 2>&1
        sync
    done
fi

# Extend deadman & soft_reboot beacon while waiting briefly for optional /run/kirin-keep
if [[ -w /sys/kernel/charlotte_deadman/timeout ]]; then
    echo 180 > /sys/kernel/charlotte_deadman/timeout || true
fi
if [[ -w /sys/kernel/charlotte_deadman/soft_reboot ]]; then
    echo 150 > /sys/kernel/charlotte_deadman/soft_reboot || true
fi

echo "kirin-mainline-capture: saved ${LOG}; waiting 10s for /run/kirin-keep before auto-reboot..."
for _ in $(seq 1 2); do
    if [[ -e /run/kirin-keep ]]; then
        echo "kirin-mainline-capture: /run/kirin-keep detected — disarming deadman & soft_reboot and staying up."
        if [[ -w /sys/kernel/charlotte_deadman/timeout ]]; then
            echo 0 > /sys/kernel/charlotte_deadman/timeout || true
        fi
        if [[ -w /sys/kernel/charlotte_deadman/soft_reboot ]]; then
            echo 0 > /sys/kernel/charlotte_deadman/soft_reboot || true
        fi
        exit 0
    fi
    sleep 5
done

echo "kirin-mainline-capture: auto-returning to stock 5.10 Fedora 45..."
sync
if [[ -w /sys/kernel/charlotte_deadman/timeout ]]; then
    echo 0 > /sys/kernel/charlotte_deadman/timeout || true
fi
if [[ -w /sys/kernel/charlotte_deadman/soft_reboot ]]; then
    echo 0 > /sys/kernel/charlotte_deadman/soft_reboot || true
fi
systemctl reboot
