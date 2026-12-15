#!/usr/bin/env bash
set -euo pipefail

echo "=== 1. FAT32 One-Shot GRUB Env ==="
sudo grub2-editenv /boot/efi/EFI/kirin-mainline/grubenv list 2>/dev/null || echo "(not initialized)"

echo ""
echo "=== 2. Headless Capture Logs (/var/log/kirin-mainline) ==="
if [[ -d /var/log/kirin-mainline ]]; then
    ls -lht /var/log/kirin-mainline/ | head -n 10
    if [[ -f /var/log/kirin-mainline/latest.log ]]; then
        echo "--- Summary of latest.log ---"
        head -n 60 /var/log/kirin-mainline/latest.log
    fi
else
    echo "(no capture logs yet)"
fi

echo ""
echo "=== 3. Pstore / Ramoops Archive (/var/lib/systemd/pstore) ==="
sudo ls -lht /var/lib/systemd/pstore/ 2>/dev/null || echo "(empty)"
if sudo test -f /var/lib/systemd/pstore/console-ramoops-0; then
    echo "--- Tail of console-ramoops-0 (last 80 lines) ---"
    sudo tail -n 80 /var/lib/systemd/pstore/console-ramoops-0
fi
