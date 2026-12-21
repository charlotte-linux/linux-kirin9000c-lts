#!/usr/bin/env bash
set -euo pipefail

# Build self-contained RPM, DEB, and Arch Linux ARM (.pkg.tar.zst) kernel
# packages from a single compiled out/6.18 artifact tree (+ optional BTF-matched
# hvgr_kmd.ko bundled into extra/hvgr_kmd.ko).
#
# Usage:
#   ./packaging/build-packages.sh [options]
#
# Options / Environment:
#   OUT_DIR       Built kernel artifacts dir (default: out/6.18)
#   HVGR_KO       Path to matching hvgr_kmd.ko to bundle (optional)
#   PKG_RELEASE   Package release number (default: 1)
#   DIST_DIR      Output directory for packages (default: dist)
#   FORMATS       Space-separated subset of: rpm deb arch (default: "rpm deb arch")

REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT_DIR="${OUT_DIR:-${REPO_ROOT}/out/6.18}"
HVGR_KO="${HVGR_KO:-}"
PKG_RELEASE="${PKG_RELEASE:-1}"
DIST_DIR="${DIST_DIR:-${REPO_ROOT}/dist}"
FORMATS="${FORMATS:-rpm deb arch}"

VMLINUZ="$(ls -1 "${OUT_DIR}"/vmlinuz-* 2>/dev/null | head -n 1 || true)"
if [[ -z "$VMLINUZ" || ! -f "$VMLINUZ" ]]; then
    echo "[pkg] ERROR: No vmlinuz-* found in ${OUT_DIR}. Run 'make build' first." >&2
    exit 1
fi

KREL="${VMLINUZ##*/vmlinuz-}"
PKG_VER="${KREL%%-*}"
MOD_SRC="${OUT_DIR}/modules/lib/modules/${KREL}"
CONFIG_SRC="${OUT_DIR}/config-${KREL}"
SYSMAP_SRC="${OUT_DIR}/System.map-${KREL}"
DTB_DEFAULT="${OUT_DIR}/dtb-${KREL}"
DTBS_DIR="${OUT_DIR}/dtbs"
GRUB_HOOK="${REPO_ROOT}/packaging/42_kirin9000c_lts"

if [[ ! -d "$MOD_SRC" ]]; then
    echo "[pkg] ERROR: Missing modules directory: ${MOD_SRC}" >&2
    exit 1
fi

WORK="$(mktemp -d /tmp/kirin-pkg.XXXXXX)"
trap 'rm -rf "$WORK"' EXIT

# Stage clean modules tree + stripped (BTF-preserving) hvgr_kmd.ko once
STAGE_MOD="${WORK}/modules/${KREL}"
mkdir -p "$(dirname "$STAGE_MOD")"
cp -a "$MOD_SRC" "$STAGE_MOD"
# Remove build/source host symlinks before packaging
rm -f "${STAGE_MOD}/build" "${STAGE_MOD}/source"

HVGR_DESC="without hvgr_kmd"
if [[ -n "$HVGR_KO" ]]; then
    if [[ ! -f "$HVGR_KO" ]]; then
        echo "[pkg] ERROR: HVGR_KO not found: ${HVGR_KO}" >&2
        exit 1
    fi
    install -Dm644 "$HVGR_KO" "${STAGE_MOD}/extra/hvgr_kmd.ko"
    # strip --strip-debug shrinks ~26 MiB -> ~1.1 MiB while preserving .BTF/.BTF.base
    strip --strip-debug "${STAGE_MOD}/extra/hvgr_kmd.ko"
    HVGR_DESC="with BTF-matched hvgr_kmd.ko"
fi

# Collect all DTBs into a clean directory
STAGE_DTBS="${WORK}/dtbs/hisilicon"
mkdir -p "$STAGE_DTBS"
if [[ -d "$DTBS_DIR" ]]; then
    cp -f "${DTBS_DIR}"/*.dtb "$STAGE_DTBS/" 2>/dev/null || true
fi
if [[ -f "$DTB_DEFAULT" && ! -f "${STAGE_DTBS}/charlotte-w515x.dtb" ]]; then
    cp -f "$DTB_DEFAULT" "${STAGE_DTBS}/charlotte-w515x.dtb"
fi

mkdir -p "$DIST_DIR"
echo "[pkg] Packaging ${KREL} (ver=${PKG_VER}, rel=${PKG_RELEASE}, ${HVGR_DESC}) -> ${DIST_DIR}"

build_rpm() {
    if ! command -v rpmbuild >/dev/null 2>&1; then
        echo "[pkg] ERROR: rpmbuild not found (cannot build RPM)." >&2
        return 1
    fi
    echo "[pkg] Building RPM ..."
    local top="${WORK}/rpmbuild"
    mkdir -p "$top"/{BUILD,RPMS,SOURCES,SPECS,SRPMS}

    cat > "${top}/SPECS/linux-kirin9000c-lts.spec" <<EOF
%global debug_package %{nil}
%global __strip /bin/true
%global __brp_strip /bin/true
%global __brp_strip_comment_note /bin/true
%global __brp_strip_static_archive /bin/true
%global __brp_check_rpaths %{nil}
%global __brp_mangle_shebangs %{nil}
%global _build_id_links none

Name:           linux-kirin9000c-lts
Version:        ${PKG_VER}
Release:        ${PKG_RELEASE}
Summary:        Mainline Linux ${PKG_VER} LTS kernel for HiSilicon Kirin 9000C (${HVGR_DESC})
License:        GPL-2.0-only
URL:            https://github.com/charlotte-linux/linux-kirin9000c-lts
ExclusiveArch:  aarch64
AutoReqProv:    no
Requires:       kmod
Recommends:     linux-firmware

%description
Mainline Linux ${KREL} kernel for HiSilicon Kirin 9000C (charlotte) boards
with native DPU v700 DRM/KMS, LT9611UX HDMI bridge, HUF-S UFS, PCIe0 SATA,
ASP dual-card audio, S4 hibernation, and BTF-matched Maleoon 910 hvgr_kmd.ko.

%install
install -Dm644 "${VMLINUZ}" "%{buildroot}/boot/vmlinuz-${KREL}"
install -Dm644 "${CONFIG_SRC}" "%{buildroot}/boot/config-${KREL}"
install -Dm644 "${SYSMAP_SRC}" "%{buildroot}/boot/System.map-${KREL}"
install -d "%{buildroot}/boot/dtb-${KREL}/hisilicon"
cp -a "${STAGE_DTBS}/"*.dtb "%{buildroot}/boot/dtb-${KREL}/hisilicon/"
install -d "%{buildroot}/usr/lib/modules"
cp -a "${STAGE_MOD}" "%{buildroot}/usr/lib/modules/${KREL}"
install -Dm755 "${GRUB_HOOK}" "%{buildroot}/etc/grub.d/42_kirin9000c_lts"

%posttrans
depmod -a "${KREL}" || true
if command -v dracut >/dev/null 2>&1; then
    echo "[kirin9000c] Generating initramfs -> /boot/initramfs-${KREL}.img"
    dracut --force --kver "${KREL}" --add resume --no-hostonly-cmdline "/boot/initramfs-${KREL}.img" || true
fi
if [ ! -f /lib/firmware/jmcp_riscv_cf.bin ] && [ ! -f /usr/lib/firmware/jmcp_riscv_cf.bin ]; then
    echo "[kirin9000c] NOTE: Extract Maleoon 910 firmware jmcp_riscv_cf.bin to /lib/firmware/jmcp_riscv_cf.bin for GPU acceleration."
fi
echo "[kirin9000c] To add a GRUB entry with devicetree, run grub2-mkconfig (single-OS) or use kirin9000c-boot-harness (dual-boot)."

%postun
if [ "\$1" -eq 0 ]; then
    rm -f "/boot/initramfs-${KREL}.img"
fi

%files
%defattr(-,root,root,-)
/boot/vmlinuz-${KREL}
/boot/config-${KREL}
/boot/System.map-${KREL}
/boot/dtb-${KREL}
/usr/lib/modules/${KREL}
%config(noreplace) /etc/grub.d/42_kirin9000c_lts
EOF

    rpmbuild --define "_topdir ${top}" --target aarch64 -bb "${top}/SPECS/linux-kirin9000c-lts.spec" >/dev/null
    local out_rpm="${DIST_DIR}/linux-kirin9000c-lts-${PKG_VER}-${PKG_RELEASE}.aarch64.rpm"
    cp -f "${top}/RPMS/aarch64/linux-kirin9000c-lts-${PKG_VER}-${PKG_RELEASE}.aarch64.rpm" "$out_rpm"
    echo "[pkg] Created: ${out_rpm}"
}

build_deb() {
    if ! command -v dpkg-deb >/dev/null 2>&1; then
        echo "[pkg] ERROR: dpkg-deb not found (cannot build DEB)." >&2
        return 1
    fi
    echo "[pkg] Building DEB ..."
    local root="${WORK}/deb"
    mkdir -p "${root}/DEBIAN" \
             "${root}/boot/dtb-${KREL}/hisilicon" \
             "${root}/lib/modules" \
             "${root}/etc/grub.d"

    install -m644 "$VMLINUZ"    "${root}/boot/vmlinuz-${KREL}"
    install -m644 "$CONFIG_SRC" "${root}/boot/config-${KREL}"
    install -m644 "$SYSMAP_SRC" "${root}/boot/System.map-${KREL}"
    cp -a "${STAGE_DTBS}/"*.dtb "${root}/boot/dtb-${KREL}/hisilicon/"
    cp -a "$STAGE_MOD"          "${root}/lib/modules/${KREL}"
    install -m755 "$GRUB_HOOK"  "${root}/etc/grub.d/42_kirin9000c_lts"

    local inst_kb
    inst_kb="$(du -sk "$root" | awk '{print $1}')"

    cat > "${root}/DEBIAN/control" <<EOF
Package: linux-kirin9000c-lts
Version: ${PKG_VER}-${PKG_RELEASE}
Architecture: arm64
Maintainer: charlotte-linux <https://github.com/charlotte-linux>
Section: kernel
Priority: optional
Installed-Size: ${inst_kb}
Depends: kmod
Recommends: initramfs-tools | dracut, firmware-realtek | linux-firmware
Homepage: https://github.com/charlotte-linux/linux-kirin9000c-lts
Description: Mainline Linux ${PKG_VER} LTS kernel for HiSilicon Kirin 9000C
 Mainline Linux ${KREL} kernel (${HVGR_DESC}) for HiSilicon Kirin 9000C
 (charlotte) boards with native DPU v700 DRM/KMS, LT9611UX HDMI bridge,
 HUF-S UFS, PCIe0 SATA, ASP dual-card audio, and S4 hibernation.
EOF

    cat > "${root}/DEBIAN/conffiles" <<EOF
/etc/grub.d/42_kirin9000c_lts
EOF

    cat > "${root}/DEBIAN/postinst" <<EOF
#!/bin/sh
set -e
depmod -a "${KREL}" || true
if command -v update-initramfs >/dev/null 2>&1; then
    echo "[kirin9000c] Generating initramfs -> /boot/initrd.img-${KREL}"
    update-initramfs -c -k "${KREL}" || true
elif command -v dracut >/dev/null 2>&1; then
    echo "[kirin9000c] Generating initramfs -> /boot/initramfs-${KREL}.img"
    dracut --force --kver "${KREL}" --add resume --no-hostonly-cmdline "/boot/initramfs-${KREL}.img" || true
fi
if [ ! -f /lib/firmware/jmcp_riscv_cf.bin ] && [ ! -f /usr/lib/firmware/jmcp_riscv_cf.bin ]; then
    echo "[kirin9000c] NOTE: Extract Maleoon 910 firmware jmcp_riscv_cf.bin to /lib/firmware/jmcp_riscv_cf.bin for GPU acceleration."
fi
echo "[kirin9000c] Run 'sudo update-grub' to add the Kirin 9000C boot entry (with devicetree)."
EOF
    chmod 0755 "${root}/DEBIAN/postinst"

    cat > "${root}/DEBIAN/postrm" <<EOF
#!/bin/sh
set -e
if [ "\$1" = "remove" ] || [ "\$1" = "purge" ]; then
    rm -f "/boot/initrd.img-${KREL}" "/boot/initramfs-${KREL}.img"
fi
EOF
    chmod 0755 "${root}/DEBIAN/postrm"

    local out_deb="${DIST_DIR}/linux-kirin9000c-lts_${PKG_VER}-${PKG_RELEASE}_arm64.deb"
    dpkg-deb --root-owner-group -Zxz --build "$root" "$out_deb" >/dev/null
    echo "[pkg] Created: ${out_deb}"
}

build_arch() {
    if ! command -v zstd >/dev/null 2>&1; then
        echo "[pkg] ERROR: zstd not found (cannot build Arch package)." >&2
        return 1
    fi
    echo "[pkg] Building Arch Linux ARM (.pkg.tar.zst) ..."
    local root="${WORK}/arch"
    mkdir -p "${root}/usr/lib/modules" \
             "${root}/boot/dtbs/linux-kirin9000c-lts/hisilicon" \
             "${root}/etc/mkinitcpio.d" \
             "${root}/etc/grub.d"

    cp -a "$STAGE_MOD"          "${root}/usr/lib/modules/${KREL}"
    install -m644 "$VMLINUZ"    "${root}/usr/lib/modules/${KREL}/vmlinuz"
    printf 'linux-kirin9000c-lts\n' > "${root}/usr/lib/modules/${KREL}/pkgbase"
    install -m644 "$CONFIG_SRC" "${root}/usr/lib/modules/${KREL}/config"
    install -m644 "$SYSMAP_SRC" "${root}/usr/lib/modules/${KREL}/System.map"
    cp -a "${STAGE_DTBS}/"*.dtb "${root}/boot/dtbs/linux-kirin9000c-lts/hisilicon/"
    install -m755 "$GRUB_HOOK"  "${root}/etc/grub.d/42_kirin9000c_lts"

    cat > "${root}/etc/mkinitcpio.d/linux-kirin9000c-lts.preset" <<EOF
# mkinitcpio preset file for the 'linux-kirin9000c-lts' package
ALL_kver="/boot/vmlinuz-linux-kirin9000c-lts"

PRESETS=('default' 'fallback')

default_image="/boot/initramfs-linux-kirin9000c-lts.img"
fallback_image="/boot/initramfs-linux-kirin9000c-lts-fallback.img"
fallback_options="-S autodetect"
EOF

    local builddate size_bytes
    builddate="$(date +%s)"
    size_bytes="$(du -sb "$root" | awk '{print $1}')"

    cat > "${root}/.PKGINFO" <<EOF
pkgname = linux-kirin9000c-lts
pkgbase = linux-kirin9000c-lts
pkgver = ${PKG_VER}-${PKG_RELEASE}
pkgdesc = Mainline Linux ${PKG_VER} LTS kernel for HiSilicon Kirin 9000C (${HVGR_DESC})
url = https://github.com/charlotte-linux/linux-kirin9000c-lts
builddate = ${builddate}
packager = charlotte-linux <https://github.com/charlotte-linux>
size = ${size_bytes}
arch = aarch64
license = GPL-2.0-only
depend = coreutils
depend = kmod
optdepend = mkinitcpio: automatic initramfs generation
optdepend = grub: bootloader with /etc/grub.d/42_kirin9000c_lts support
optdepend = linux-firmware: Realtek RTL8153 USB NIC firmware
backup = etc/mkinitcpio.d/linux-kirin9000c-lts.preset
backup = etc/grub.d/42_kirin9000c_lts
EOF

    cat > "${root}/.INSTALL" <<EOF
post_install() {
    depmod -a "${KREL}" || true
    if [ ! -f /boot/vmlinuz-linux-kirin9000c-lts ]; then
        cp -f "/usr/lib/modules/${KREL}/vmlinuz" /boot/vmlinuz-linux-kirin9000c-lts || true
    fi
    if [ ! -f /lib/firmware/jmcp_riscv_cf.bin ] && [ ! -f /usr/lib/firmware/jmcp_riscv_cf.bin ]; then
        echo "[kirin9000c] NOTE: Extract Maleoon 910 firmware jmcp_riscv_cf.bin to /usr/lib/firmware/jmcp_riscv_cf.bin for GPU acceleration."
    fi
    echo "[kirin9000c] Run 'sudo grub-mkconfig -o /boot/grub/grub.cfg' to add the Kirin 9000C entry (with devicetree)."
}

post_upgrade() {
    post_install
}

post_remove() {
    rm -f /boot/vmlinuz-linux-kirin9000c-lts \
          /boot/initramfs-linux-kirin9000c-lts.img \
          /boot/initramfs-linux-kirin9000c-lts-fallback.img
}
EOF

    # Generate standard gzipped .MTREE manifest for pacman -Qkk verification
    python3 - "$root" <<'PYEOF'
import gzip, hashlib, os, stat, sys

root = sys.argv[1]
lines = ["#mtree", "/set type=file uid=0 gid=0 mode=644"]

def esc(p):
    return p.replace("\\", "\\134").replace(" ", "\\040")

entries = [".PKGINFO", ".INSTALL"]
for dirpath, dirnames, filenames in os.walk(root):
    dirnames.sort()
    filenames.sort()
    rel_dir = os.path.relpath(dirpath, root)
    if rel_dir != ".":
        entries.append(rel_dir)
    for fn in filenames:
        if rel_dir == "." and fn in (".PKGINFO", ".INSTALL", ".MTREE"):
            continue
        entries.append(os.path.join(rel_dir, fn) if rel_dir != "." else fn)

for rel in entries:
    full = os.path.join(root, rel)
    st = os.lstat(full)
    mode = oct(stat.S_IMODE(st.st_mode))[2:]
    mt = int(st.st_mtime)
    p = "./" + esc(rel)
    if stat.S_ISDIR(st.st_mode):
        lines.append(f"{p} time={mt}.0 mode={mode} type=dir")
    elif stat.S_ISLNK(st.st_mode):
        target = esc(os.readlink(full))
        lines.append(f"{p} time={mt}.0 mode={mode} type=link link={target}")
    else:
        h = hashlib.sha256()
        with open(full, "rb") as f:
            for chunk in iter(lambda: f.read(65536), b""):
                h.update(chunk)
        lines.append(f"{p} time={mt}.0 mode={mode} size={st.st_size} sha256digest={h.hexdigest()}")

with gzip.GzipFile(os.path.join(root, ".MTREE"), mode="wb", mtime=0) as gz:
    gz.write(("\n".join(lines) + "\n").encode("utf-8"))
PYEOF

    local out_pkg="${DIST_DIR}/linux-kirin9000c-lts-${PKG_VER}-${PKG_RELEASE}-aarch64.pkg.tar.zst"
    # libalpm requires metadata files (.PKGINFO, .MTREE, .INSTALL) at the start of the archive
    (
        cd "$root"
        tar --owner=0 --group=0 --numeric-owner -cf - \
            .PKGINFO .MTREE .INSTALL boot etc usr \
            | zstd -T0 -15 -q -o "$out_pkg"
    )
    echo "[pkg] Created: ${out_pkg}"
}

for fmt in $FORMATS; do
    case "$fmt" in
        rpm)  build_rpm ;;
        deb)  build_deb ;;
        arch) build_arch ;;
        *)    echo "[pkg] ERROR: Unknown format '${fmt}' (expected: rpm, deb, arch)" >&2; exit 1 ;;
    esac
done

(
    cd "$DIST_DIR"
    rm -f SHA256SUMS.txt
    sha256sum linux-kirin9000c-lts* > SHA256SUMS.txt
)
echo ""
echo "[pkg] Packaging complete:"
ls -lh "$DIST_DIR"
