#!/usr/bin/env bash
set -euo pipefail

TRACK="${1:?Usage: build-kernel.sh <track> <src_dir> <obj_dir> <out_dir> <jobs>}"
SRC_DIR="${2:?}"
OBJ_DIR="${3:?}"
OUT_DIR="${4:?}"
JOBS="${5:-$(nproc)}"
DTB="${DTB:-charlotte-w515x.dtb}"

REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
LOCALVER=""

if [[ ! -d "$SRC_DIR" ]]; then
    echo "[build] ERROR: Source tree $SRC_DIR not found. Run: make prepare TRACK=${TRACK}" >&2
    exit 1
fi

mkdir -p "$OBJ_DIR" "$OUT_DIR"

if [[ ! -f "$OBJ_DIR/.config" || "${RECONFIG:-0}" == "1" ]]; then
    echo "[build] Generating base arm64 defconfig in $OBJ_DIR ..."
    make -C "$SRC_DIR" O="$OBJ_DIR" ARCH=arm64 defconfig

    shopt -s nullglob
    frags=("${REPO_ROOT}/configs"/[0-9][0-9]-*.fragment)
    if [[ ${#frags[@]} -gt 0 ]]; then
        echo "[build] Merging ${#frags[@]} config fragments:"
        printf "  - %s\n" "${frags[@]}"
        ARCH=arm64 "$SRC_DIR/scripts/kconfig/merge_config.sh" -m -O "$OBJ_DIR" "$OBJ_DIR/.config" "${frags[@]}"
        make -C "$SRC_DIR" O="$OBJ_DIR" ARCH=arm64 olddefconfig
    fi
else
    echo "[build] Reusing existing $OBJ_DIR/.config (set RECONFIG=1 to regenerate)"
fi

dtb_targets=("hisilicon/${DTB}")
if [[ "$DTB" != "charlotte-9000c.dtb" && -f "${SRC_DIR}/arch/arm64/boot/dts/hisilicon/charlotte-9000c.dts" ]]; then
    dtb_targets+=("hisilicon/charlotte-9000c.dtb")
fi

echo "[build] Building Image, ${dtb_targets[*]}, and modules (-j${JOBS}) ..."
make -C "$SRC_DIR" O="$OBJ_DIR" ARCH=arm64 LOCALVERSION="${LOCALVER}" -j"${JOBS}" \
    Image "${dtb_targets[@]}" modules

KREL="$(cat "${OBJ_DIR}/include/config/kernel.release" 2>/dev/null || make -s --no-print-directory -C "$SRC_DIR" O="$OBJ_DIR" ARCH=arm64 LOCALVERSION="${LOCALVER}" kernelrelease)"
echo "[build] Staging artifacts for ${KREL} -> ${OUT_DIR}"

cp -v "${OBJ_DIR}/arch/arm64/boot/Image" "${OUT_DIR}/vmlinuz-${KREL}"
cp -v "${OBJ_DIR}/arch/arm64/boot/dts/hisilicon/${DTB}" "${OUT_DIR}/dtb-${KREL}"
mkdir -p "${OUT_DIR}/dtbs"
for t in "${dtb_targets[@]}"; do
    cp -f "${OBJ_DIR}/arch/arm64/boot/dts/${t}" "${OUT_DIR}/dtbs/"
done
cp -v "${OBJ_DIR}/System.map" "${OUT_DIR}/System.map-${KREL}"
cp -v "${OBJ_DIR}/.config" "${OUT_DIR}/config-${KREL}"

rm -rf "${OUT_DIR}/modules"
make -C "$SRC_DIR" O="$OBJ_DIR" ARCH=arm64 LOCALVERSION="${LOCALVER}" \
    INSTALL_MOD_PATH="${OUT_DIR}/modules" INSTALL_MOD_STRIP=1 modules_install

echo "[build] Done! Artifacts in ${OUT_DIR}:"
ls -lh "${OUT_DIR}"
