#!/usr/bin/env bash
set -euo pipefail

RED='\033[0;31m'
GRN='\033[0;32m'
YLW='\033[0;33m'
RST='\033[0m'

missing_build=()
missing_boot=()

check_cmd() {
    local cmd="$1" pkg="$2" group="$3"
    if command -v "$cmd" >/dev/null 2>&1; then
        printf "${GRN}[OK]${RST}   %-16s (%s)\n" "$cmd" "$(command -v "$cmd")"
    else
        printf "${RED}[MISS]${RST} %-16s (package: %s)\n" "$cmd" "$pkg"
        if [[ "$group" == "build" ]]; then
            missing_build+=("$pkg")
        else
            missing_boot+=("$pkg")
        fi
    fi
}

check_rpm_header() {
    local hdr="$1" pkg="$2"
    if [[ -e "$hdr" ]]; then
        printf "${GRN}[OK]${RST}   %-16s (%s)\n" "$pkg" "$hdr"
    else
        printf "${RED}[MISS]${RST} %-16s (missing %s)\n" "$pkg" "$hdr"
        missing_build+=("$pkg")
    fi
}

echo "=== Host Toolchain & Build Dependencies ==="
check_cmd gcc    gcc    build
check_cmd ld     binutils build
check_cmd make   make   build
check_cmd bc     bc     build
check_cmd flex   flex   build
check_cmd bison  bison  build
check_cmd dtc    dtc    build
check_cmd perl   perl   build
check_cmd git    git    build
check_cmd tar    tar    build
check_cmd xz     xz     build
check_rpm_header /usr/include/gelf.h        elfutils-libelf-devel
check_rpm_header /usr/include/openssl/ssl.h openssl-devel

echo ""
echo "=== Headless Boot & Debug Utilities ==="
check_cmd dracut        dracut         boot
check_cmd grub2-editenv grub2-tools    boot
check_cmd sshd          openssh-server boot

echo ""
if [[ ${#missing_build[@]} -eq 0 && ${#missing_boot[@]} -eq 0 ]]; then
    echo -e "${GRN}All dependencies satisfied.${RST}"
    exit 0
fi

all_missing=()
for p in "${missing_build[@]}" "${missing_boot[@]}"; do
    [[ " ${all_missing[*]:-} " == *" $p "* ]] || all_missing+=("$p")
done

echo -e "${YLW}Install missing packages on Fedora:${RST}"
echo "  sudo dnf install -y ${all_missing[*]}"
exit 1
