#!/usr/bin/env bash
set -euo pipefail

VER="${1:?Usage: fetch-kernel.sh <version> <tarball_dir>}"
TARBALL_DIR="${2:?Usage: fetch-kernel.sh <version> <tarball_dir>}"

MAJOR="${VER%%.*}"
URL="https://cdn.kernel.org/pub/linux/kernel/v${MAJOR}.x/linux-${VER}.tar.xz"
DEST="${TARBALL_DIR}/linux-${VER}.tar.xz"

mkdir -p "$TARBALL_DIR"

if [[ -f "$DEST" ]]; then
    echo "[fetch] Using cached tarball: $DEST ($(du -h "$DEST" | awk '{print $1}'))"
    exit 0
fi

echo "[fetch] Downloading $URL -> $DEST"
curl -fL --progress-bar -o "${DEST}.part" "$URL"
mv "${DEST}.part" "$DEST"
echo "[fetch] Downloaded: $DEST ($(du -h "$DEST" | awk '{print $1}'))"
