#!/usr/bin/env bash
set -euo pipefail

RED='\033[0;31m'
GRN='\033[0;32m'
YLW='\033[0;33m'
RST='\033[0m'

missing_build=()

detect_pkg_mgr() {
    if command -v dnf >/dev/null 2>&1; then
        echo "dnf"
    elif command -v apt-get >/dev/null 2>&1; then
        echo "apt"
    elif command -v pacman >/dev/null 2>&1; then
        echo "pacman"
    else
        echo "unknown"
    fi
}

PKG_MGR="$(detect_pkg_mgr)"

pkg_name() {
    local key="$1"
    case "${PKG_MGR}:${key}" in
        dnf:dtc)       echo "dtc" ;;
        apt:dtc)       echo "device-tree-compiler" ;;
        pacman:dtc)    echo "dtc" ;;
        dnf:pahole)    echo "dwarves" ;;
        apt:pahole)    echo "dwarves" ;;
        pacman:pahole) echo "pahole" ;;
        dnf:libelf)    echo "elfutils-libelf-devel" ;;
        apt:libelf)    echo "libelf-dev" ;;
        pacman:libelf) echo "libelf" ;;
        dnf:openssl)   echo "openssl-devel" ;;
        apt:openssl)   echo "libssl-dev" ;;
        pacman:openssl)echo "openssl" ;;
        *)             echo "$key" ;;
    esac
}

check_cmd() {
    local cmd="$1" key="$2"
    if command -v "$cmd" >/dev/null 2>&1; then
        printf "${GRN}[OK]${RST}   %-16s (%s)\n" "$cmd" "$(command -v "$cmd")"
    else
        local pkg
        pkg="$(pkg_name "$key")"
        printf "${RED}[MISS]${RST} %-16s (package: %s)\n" "$cmd" "$pkg"
        missing_build+=("$pkg")
    fi
}

check_header() {
    local hdr="$1" key="$2"
    if [[ -e "$hdr" ]]; then
        printf "${GRN}[OK]${RST}   %-16s (%s)\n" "$key" "$hdr"
    else
        local pkg
        pkg="$(pkg_name "$key")"
        printf "${RED}[MISS]${RST} %-16s (missing %s, package: %s)\n" "$key" "$hdr" "$pkg"
        missing_build+=("$pkg")
    fi
}

check_any_opt() {
    local label="$1"; shift
    for cmd in "$@"; do
        if command -v "$cmd" >/dev/null 2>&1; then
            printf "${GRN}[OK]${RST}   %-16s (%s)\n" "$label" "$(command -v "$cmd")"
            return 0
        fi
    done
    printf "${YLW}[OPT]${RST}  %-16s (none of: %s)\n" "$label" "$*"
}

echo "=== Host Toolchain & Kernel Build Dependencies ==="
check_cmd gcc    gcc
check_cmd ld     binutils
check_cmd make   make
check_cmd bc     bc
check_cmd flex   flex
check_cmd bison  bison
check_cmd dtc    dtc
check_cmd pahole pahole
check_cmd perl   perl
check_cmd git    git
check_cmd tar    tar
check_cmd xz     xz
check_cmd curl   curl
check_header /usr/include/gelf.h        libelf
check_header /usr/include/openssl/ssl.h openssl

echo ""
echo "=== Optional Install / Boot Utilities ==="
check_any_opt initramfs dracut update-initramfs mkinitcpio
check_any_opt grub-env  grub2-editenv grub-editenv

echo ""
if [[ ${#missing_build[@]} -eq 0 ]]; then
    echo -e "${GRN}All build dependencies satisfied.${RST}"
    exit 0
fi

uniq_missing=()
for p in "${missing_build[@]}"; do
    [[ " ${uniq_missing[*]:-} " == *" $p "* ]] || uniq_missing+=("$p")
done

case "$PKG_MGR" in
    dnf)    echo -e "${YLW}Install missing packages:${RST}\n  sudo dnf install -y ${uniq_missing[*]}" ;;
    apt)    echo -e "${YLW}Install missing packages:${RST}\n  sudo apt-get install -y ${uniq_missing[*]}" ;;
    pacman) echo -e "${YLW}Install missing packages:${RST}\n  sudo pacman -S --needed ${uniq_missing[*]}" ;;
    *)      echo -e "${YLW}Missing packages:${RST} ${uniq_missing[*]}" ;;
esac
exit 1
