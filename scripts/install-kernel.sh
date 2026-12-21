#!/usr/bin/env bash
set -euo pipefail

# Universal kernel installer for linux-kirin9000c-lts.
# Installs vmlinuz, DTB(s), modules (with build/source symlinks for DKMS),
# and generates an initramfs using the host distro's tool (dracut /
# update-initramfs / mkinitcpio). Does NOT touch GRUB unless UPDATE_GRUB=1.

TRACK="${1:?Usage: install-kernel.sh <track> <src_dir> <obj_dir> <out_dir>}"
SRC_DIR="${2:?}"
OBJ_DIR="${3:?}"
OUT_DIR="${4:?}"

BOOT_DIR="${BOOT_DIR:-/boot}"
UPDATE_GRUB="${UPDATE_GRUB:-0}"
KEEP_EXTRA="${KEEP_EXTRA:-0}"

if [[ $EUID -ne 0 ]]; then
    echo "[install] ERROR: Must be run as root (e.g. sudo make install)." >&2
    exit 1
fi

vmlinuz="$(ls -1 "${OUT_DIR}"/vmlinuz-* 2>/dev/null | head -n 1 || true)"
if [[ -z "$vmlinuz" || ! -f "$vmlinuz" ]]; then
    echo "[install] ERROR: No built kernel in ${OUT_DIR}. Run 'make build TRACK=${TRACK}' first." >&2
    exit 1
fi

KREL="${vmlinuz##*/vmlinuz-}"
dtb="${OUT_DIR}/dtb-${KREL}"
mod_src="${OUT_DIR}/modules/lib/modules/${KREL}"

if [[ ! -f "$dtb" || ! -d "$mod_src" ]]; then
    echo "[install] ERROR: Incomplete build artifacts in ${OUT_DIR} for ${KREL}." >&2
    exit 1
fi

echo "[install] Installing ${KREL} -> ${BOOT_DIR} and /lib/modules/${KREL}"
install -d "${BOOT_DIR}"
install -Dm644 "$vmlinuz" "${BOOT_DIR}/vmlinuz-${KREL}"
install -Dm644 "$dtb"     "${BOOT_DIR}/dtb-${KREL}"
[[ -f "${OUT_DIR}/config-${KREL}" ]]     && install -Dm644 "${OUT_DIR}/config-${KREL}"     "${BOOT_DIR}/config-${KREL}"
[[ -f "${OUT_DIR}/System.map-${KREL}" ]] && install -Dm644 "${OUT_DIR}/System.map-${KREL}" "${BOOT_DIR}/System.map-${KREL}"

if [[ -d "${OUT_DIR}/dtbs" ]]; then
    install -d "${BOOT_DIR}/dtb-${KREL}-all"
    cp -af "${OUT_DIR}/dtbs/"*.dtb "${BOOT_DIR}/dtb-${KREL}-all/" 2>/dev/null || true
fi

had_hvgr=0
extra_bak=""
if [[ -d "/lib/modules/${KREL}/extra" ]]; then
    [[ -f "/lib/modules/${KREL}/extra/hvgr_kmd.ko" ]] && had_hvgr=1
    if [[ "$KEEP_EXTRA" == "1" ]]; then
        extra_bak="$(mktemp -d /tmp/kirin-extra.XXXXXX)"
        cp -a "/lib/modules/${KREL}/extra" "${extra_bak}/extra"
    fi
fi

rm -rf "/lib/modules/${KREL}"
cp -a "$mod_src" "/lib/modules/${KREL}"
if [[ -n "$extra_bak" ]]; then
    cp -a "${extra_bak}/extra" "/lib/modules/${KREL}/extra"
    rm -rf "$extra_bak"
fi

# Maintain valid build/source symlinks so DKMS / out-of-tree modules work cleanly
[[ -d "$OBJ_DIR" ]] && ln -sfn "$OBJ_DIR" "/lib/modules/${KREL}/build"
[[ -d "$SRC_DIR" ]] && ln -sfn "$SRC_DIR" "/lib/modules/${KREL}/source"

depmod -a "$KREL"

# Generate initramfs with whichever generator the host distribution provides
initrd_path=""
if command -v dracut >/dev/null 2>&1; then
    initrd_path="${BOOT_DIR}/initramfs-${KREL}.img"
    echo "[install] Generating initramfs via dracut -> ${initrd_path}"
    dracut --force --kver "$KREL" --add resume --no-hostonly-cmdline "$initrd_path"
elif command -v update-initramfs >/dev/null 2>&1; then
    initrd_path="/boot/initrd.img-${KREL}"
    echo "[install] Generating initramfs via update-initramfs -> ${initrd_path}"
    update-initramfs -c -k "$KREL"
    if [[ "$BOOT_DIR" != "/boot" && -f "$initrd_path" ]]; then
        install -Dm644 "$initrd_path" "${BOOT_DIR}/initramfs-${KREL}.img"
        initrd_path="${BOOT_DIR}/initramfs-${KREL}.img"
    fi
elif command -v mkinitcpio >/dev/null 2>&1; then
    initrd_path="${BOOT_DIR}/initramfs-${KREL}.img"
    echo "[install] Generating initramfs via mkinitcpio -> ${initrd_path}"
    mkinitcpio -k "$KREL" -g "$initrd_path"
else
    echo "[install] WARNING: No initramfs generator found (dracut/update-initramfs/mkinitcpio); skipped initramfs." >&2
fi

if [[ "$UPDATE_GRUB" == "1" ]]; then
    if command -v update-grub >/dev/null 2>&1; then
        echo "[install] Updating GRUB via update-grub ..."
        update-grub
    elif command -v grub2-mkconfig >/dev/null 2>&1; then
        for cfg in /boot/grub2/grub.cfg /boot/efi/EFI/fedora/grub.cfg; do
            if [[ -f "$cfg" ]]; then
                echo "[install] Updating GRUB config: $cfg"
                grub2-mkconfig -o "$cfg"
                break
            fi
        done
    else
        echo "[install] WARNING: UPDATE_GRUB=1 requested, but neither update-grub nor grub2-mkconfig was found." >&2
    fi
fi

echo ""
echo "[install] Installed ${KREL}:"
echo "  Kernel:    ${BOOT_DIR}/vmlinuz-${KREL}"
echo "  DTB:       ${BOOT_DIR}/dtb-${KREL}"
[[ -n "$initrd_path" ]] && echo "  Initramfs: ${initrd_path}"
echo "  Modules:   /lib/modules/${KREL}"

if [[ "$had_hvgr" == "1" ]] || grep -q "^CONFIG_DEBUG_INFO_BTF_MODULES=y" "${OUT_DIR}/config-${KREL}" 2>/dev/null; then
    echo ""
    echo "[install] NOTE: Rebuild out-of-tree GPU module so BTF matches the new vmlinux:"
    echo "  make -C ../kirin9000c-hvgr-dkms KDIR=/lib/modules/${KREL}/build clean install"
fi
