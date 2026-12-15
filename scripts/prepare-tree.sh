#!/usr/bin/env bash
set -euo pipefail

TRACK="${1:?Usage: prepare-tree.sh <track> <kernel_ver> <tarball_dir> <src_dir>}"
VER="${2:?}"
TARBALL_DIR="${3:?}"
SRC_DIR="${4:?}"

REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TARBALL="${TARBALL_DIR}/linux-${VER}.tar.xz"
PATCH_DIR="${REPO_ROOT}/patches/${TRACK}"

if [[ ! -f "$TARBALL" ]]; then
    echo "[prepare] ERROR: Missing tarball $TARBALL (run make fetch TRACK=${TRACK})" >&2
    exit 1
fi

mkdir -p "$(dirname "$SRC_DIR")"

if [[ -d "$SRC_DIR/.git" ]]; then
    echo "[prepare] Resetting existing tree $SRC_DIR to baseline tag..."
    git -C "$SRC_DIR" am --abort 2>/dev/null || true
    git -C "$SRC_DIR" reset --hard baseline
    git -C "$SRC_DIR" clean -fdq
else
    rm -rf "$SRC_DIR"
    echo "[prepare] Extracting $TARBALL -> $SRC_DIR ..."
    tar -xf "$TARBALL" -C "$(dirname "$SRC_DIR")"
    echo "[prepare] Initializing local git baseline in $SRC_DIR ..."
    git -C "$SRC_DIR" init -q -b work
    git -C "$SRC_DIR" add -A
    git -C "$SRC_DIR" commit -q -m "Import upstream Linux v${VER}"
    git -C "$SRC_DIR" tag -f baseline
fi

shopt -s nullglob
patches=("${PATCH_DIR}"/[0-9][0-9][0-9][0-9]-*.patch)
if [[ ${#patches[@]} -gt 0 ]]; then
    echo "[prepare] Applying ${#patches[@]} patches from patches/${TRACK}/ ..."
    git -C "$SRC_DIR" am --3way "${patches[@]}"
else
    echo "[prepare] No numbered patches in patches/${TRACK}/ yet."
fi

# Sync staged DTS files if present
if [[ -d "${REPO_ROOT}/dts/hisilicon" ]]; then
    for f in "${REPO_ROOT}/dts/hisilicon"/*.dts "${REPO_ROOT}/dts/hisilicon"/*.dtsi; do
        cp -v "$f" "${SRC_DIR}/arch/arm64/boot/dts/hisilicon/"
    done
fi

echo "[prepare] Tree ready at $SRC_DIR (HEAD=$(git -C "$SRC_DIR" rev-parse --short HEAD))"
