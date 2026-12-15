# Bring-up Log

## 2026-12-15 — Project Initialization & Hardware Recon
- Target machine verified: `HUAWEI QingYun W515x-B016` (`SP1PANGUXM`), Byosoft UEFI `1.00.16`, Fedora 45 KDE Plasma 6 running on Kylin `5.10.97-33-9000c`.
- External references mirrored outside git (`../refs/`):
  - `gxde-9000c` (`GXDE-OS/linux-mainline-hisi-9000c`, `v6.18.66` baseline)
  - `hepburn` (`Hooo1941/kernel_huawei_hepburn`, sparse checkout of Kirin 9010/9000C drivers: `hvgr` v200/`p0000301`, `dkmd`, `echub`, `hwcxext_codec_pc`, `clk-char-cs`, `ip_regulator`, `wdt_v500`, `i2c_v400`, `gpio_hiv500`, `pinctrl_v500`, `mm_smmuv3`, `arm_ffa`, `audio`)
  - `allen` (`SkipM4/android_kernel_huawei_allen`, sparse checkout including `analog_less_machine.c`)
- Key findings before first build:
  1. `HVGR_IOCTL_VERSION (0xc0285100, 40B)` succeeded verbatim against live `/dev/hvgr0` (`gpu_id=0x10001000`, 3 GPCs).
  2. `libGFX_hisi.so.0.8.0` uses only 4 standard DRM ioctls + 1 custom 16-byte ioctl (`DRM_IOCTL_HISI_GEM_CREATE = 0xc0106440`).
  3. Onboard HDMI-A-1 routes `DPU -> /dsi@E8800000 -> lt,lt9611ux@2B (I2C4)`.
  4. `systemd-pstore` is already active and archiving `0x2fc40000` (`console-ramoops-0`), and `/watchdog0` is `hisilicon,wdtv500` @ `0xff4e1000`.
  5. Golden Hybrid Track chosen: Phase 0 on `v6.18.68` → Phase 0.5 rebase to `v7.3.9` → Phase 1–4 directly on `v7.3.x`.

## 2026-12-15 — Phase 0 Boot #1 & Root-Cause Narrowing for Boot #2
- Built `6.18.68-charlotte-w515x-g7e284058ddd1` (adapted `ufs-charlotte.c` to 6.18.68 3-arg `pwr_change_notify` in `0015`).
- Verified FAT32 one-shot `grubenv` (`/boot/efi/EFI/kirin-mainline/grubenv`) cleared `kirin_oneshot` cleanly before boot.
- Boot #1 hung silently before `ramoops_probe()` (no new console-ramoops, no `/var/log/kirin-mainline/`, user power-cycled → `AP_S_COLDBOOT`).
- Root-cause narrowing for Boot #2 (aligning tightly to proven GXDE-OS 6.18 baseline):
  1. Stripped 650+ MiB of extra mid-RAM `no-map` `reserved-memory` nodes (`hota`, `modem-s`, `modem-odt`, `uefi-rt`) from `charlotte-w515x.dts`, keeping only the proven 14 low-RAM nodes + `ramoops@2fc40000`.
  2. Disabled `CONFIG_SERIAL_UART_V500` and removed `stdout-path = &uart0` (matches verified GXDE-OS defconfig; avoids early printk hang without serial cable).
  3. Matched `DRM_SIMPLEDRM=n`, `FB_EFI=y`, `FB_SIMPLE=y`, `USB_DWC3_DUAL_ROLE=y`; moved `charlotte-deadman` to `late_initcall` and set `charlotte_deadman=0` + `pcie0` disabled on Boot #2 to isolate pure UFS+Btrfs+USB+RTL8153+ramoops boot first.
  4. Updated `custom.cfg` to use direct filenames (no Btrfs symlinks), explicit `insmod fdt`, `timeout=5`, `sleep 2` for visual GRUB confirmation, and explicit `ramoops.*` cmdline parameters.

