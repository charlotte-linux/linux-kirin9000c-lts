#!/usr/bin/env bash
set -euo pipefail

# Safely installs a built test kernel (vmlinuz, dtb, modules, dracut initramfs),
# installs the FAT32-backed one-shot GRUB custom.cfg on /dev/sdd3, installs the
# headless capture service (which ONLY activates on *-charlotte-w515x), and
# optionally arms a single one-shot boot into 'kirin-mainline-test'.
#
# Usage:
#   sudo ./scripts/install-oneshot.sh <track: 6.18|7.3> [--arm]

TRACK="${1:?Usage: sudo $0 <6.18|7.3> [--arm]}"
ARM="${2:-}"

REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT_DIR="${REPO_ROOT}/out/${TRACK}"

if [[ ! -d "$OUT_DIR" ]]; then
    echo "[install] ERROR: $OUT_DIR not found. Run: make build TRACK=${TRACK}" >&2
    exit 1
fi

VMLINUZ="$(ls -1 "${OUT_DIR}"/vmlinuz-* | head -n 1)"
KREL="${VMLINUZ##*/vmlinuz-}"
DTB="${OUT_DIR}/dtb-${KREL}"
MOD_SRC="${OUT_DIR}/modules/lib/modules/${KREL}"

if [[ ! -f "$VMLINUZ" || ! -f "$DTB" || ! -d "$MOD_SRC" ]]; then
    echo "[install] ERROR: Incomplete artifacts in ${OUT_DIR}" >&2
    exit 1
fi

echo "[install] Installing kernel ${KREL} -> /boot/kirin-mainline/ & /lib/modules/${KREL}"
mkdir -p /boot/kirin-mainline
cp -f "$VMLINUZ" "/boot/kirin-mainline/vmlinuz-${KREL}"
cp -f "$DTB"     "/boot/kirin-mainline/dtb-${KREL}"
ln -sf "vmlinuz-${KREL}" /boot/kirin-mainline/vmlinuz-test
ln -sf "dtb-${KREL}"     /boot/kirin-mainline/dtb-test

rm -rf "/lib/modules/${KREL}"
cp -a "$MOD_SRC" "/lib/modules/${KREL}"
depmod -a "$KREL"

echo "[install] Generating dracut initramfs for ${KREL} ..."
dracut --force --kver "$KREL" \
    --no-hostonly-cmdline \
    "/boot/kirin-mainline/initramfs-${KREL}.img"
ln -sf "initramfs-${KREL}.img" /boot/kirin-mainline/initramfs-test.img

echo "[install] Installing headless diagnostic capture service (only active on *-charlotte-w515x) ..."
install -Dm755 "${REPO_ROOT}/harness/systemd/kirin-mainline-capture.sh" /usr/local/libexec/kirin-mainline-capture.sh
install -Dm644 "${REPO_ROOT}/harness/systemd/kirin-mainline-capture.service" /etc/systemd/system/kirin-mainline-capture.service
systemctl daemon-reload
systemctl enable kirin-mainline-capture.service

echo "[install] Initializing FAT32 one-shot grubenv at /boot/efi/EFI/kirin-mainline/grubenv ..."
mkdir -p /boot/efi/EFI/kirin-mainline
if [[ ! -f /boot/efi/EFI/kirin-mainline/grubenv ]]; then
    grub2-editenv /boot/efi/EFI/kirin-mainline/grubenv create
fi

echo "[install] Installing custom.cfg onto /dev/sdd3 (/boot/grub/custom.cfg) for ${KREL} ..."
TMP_CFG="$(mktemp /tmp/kirin-custom.cfg.XXXXXX)"
sed "s|@KREL@|${KREL}|g" "${REPO_ROOT}/harness/grub/custom.cfg" > "$TMP_CFG"
grub2-script-check "$TMP_CFG"

MNT="$(mktemp -d /mnt/kylin-grub.XXXXXX)"
trap 'rm -f "$TMP_CFG"; umount "$MNT" 2>/dev/null || true; rmdir "$MNT" 2>/dev/null || true' EXIT
mount /dev/sdd3 "$MNT"
install -m644 "$TMP_CFG" "${MNT}/boot/grub/custom.cfg"
sync
umount "$MNT"
rmdir "$MNT"
rm -f "$TMP_CFG"
trap - EXIT

if [[ "$ARM" == "--arm" ]]; then
    grub2-editenv /boot/efi/EFI/kirin-mainline/grubenv set kirin_oneshot=kirin-mainline-test kirin_return=""
    echo "[install] ARMED ONE-SHOT BOOT -> kirin-mainline-test (${KREL})"
    echo "          Verify env:"
    grub2-editenv /boot/efi/EFI/kirin-mainline/grubenv list
    echo "          Next reboot will boot ${KREL} ONCE, then auto-return to Fedora 45 (5.10)."
else
    grub2-editenv /boot/efi/EFI/kirin-mainline/grubenv set kirin_oneshot="" kirin_return=""
    echo "[install] Installed (NOT armed). To arm a single test boot:"
    echo "          sudo grub2-editenv /boot/efi/EFI/kirin-mainline/grubenv set kirin_oneshot=kirin-mainline-test kirin_return=''"
fi
