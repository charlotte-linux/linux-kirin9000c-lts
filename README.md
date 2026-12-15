# kirin9000c-mainline

Mainline Linux kernel bring-up and engineering workspace for **HUAWEI QingYun W515x-B016** (`SP1PANGUXM`, HiSilicon **Kirin 9000C** / codename `charlotte`, **Maleoon 910** GPU) — targeting **native onboard HDMI + Maleoon 910 3D hardware acceleration + USB3 / SATA / NIC / CPUFreq / Thermal / Audio** with **zero discrete PCIe GPU** and **zero USB-TTL serial cable**.

## Strategy (Golden Hybrid Track)

1. **Phase 0 (`v6.18.68` LTS baseline)**: Establish a zero-brick, zero-serial-cable boot & debug loop (`grubenv next_entry` one-shot boot + `ramoops/pstore` at `0x2fc40000` + `wdt_v500` deadman hardware watchdog + W515x UFS/Btrfs/PCIe0 SATA/RTL8153 SSH/CPUFreq 2.487 GHz).
2. **Phase 0.5 (`v7.3.9` latest stable mainline)**: Rebase the verified ~12 core board patches (dropping discrete AMD Oland patches) onto latest stable `v7.3.x` and re-verify headless SSH boot + pstore + watchdog.
3. **Phase 1 (`v7.3.x`)**: Shared `charlotte-ffa` core transport (`SP 0x8004`) + `clk-char-cs` + `ip_regulator` (FF-A) + `i2c_v400` + `gpio_hiv500` + `pinctrl_v500` + USB 3.0 `combophy` + `spmi`/`rtc` + `thermal` + `echub` fan/thermal.
4. **Phase 2 (`v7.3.x`)**: Clean native Atomic DRM/KMS driver (`hisi-dpu`) for DPU v700 + MIPI DSI + Lontium LT9611UX HDMI 2.0 + `DRM_IOCTL_HISI_GEM_CREATE` + PRIME `dma-buf`.
5. **Phase 3 (`v7.3.x`)**: Port Maleoon 910 `hvgr` v200 (`p0000301`) KMD from GPL vendor sources and connect seamlessly to [`maleoon910-wayland-compat`](https://github.com/meanlint/maleoon910-wayland-compat).
6. **Phase 4 (`v7.3.x`)**: Onboard audio (`analog_less_machine`, `asp_codec_codecless`, `asp_hdmi_dma`, `hwcxext_codec_pc`) + `cpuidle` / daily-driver polish.

## Repository Layout

| Path | Purpose |
| :--- | :--- |
| `configs/` | Modular Kconfig fragments merged via `merge_config.sh` (shared across 6.18 and 7.3) |
| `dts/hisilicon/` | `charlotte.dtsi` and `charlotte-w515x.dts` board device tree sources |
| `dts/captures/` | Sanitized live hardware captures from stock `5.10.97-33-9000c` |
| `drivers/` | New / ported Kirin 9000C kernel drivers staged cleanly in version control |
| `patches/6.18/` | Ordered `git am` patch series for Phase 0 (`v6.18.68`) |
| `patches/7.3/` | Ordered `git am` patch series for main track (`v7.3.9+`) |
| `scripts/` | Dependency checks, kernel fetch, tree preparation, out-of-tree builds, safe one-shot install, pstore collection |
| `harness/` | Headless safety templates (GRUB one-shot entries, systemd auto-revert/log capture) |
| `docs/` | Roadmap, W515x hardware map, Maleoon 910 UMD↔KMD ABI contract, chronological bring-up log |

External upstream tarballs (`../tarballs/`) and third-party reference trees (`../refs/`) stay outside this git repository so commit history stays clean and lightweight.

## Quick Commands

```bash
make check-deps                  # Verify host build/boot tools
make prepare TRACK=6.18          # Unpack linux-6.18.68 and apply patches/6.18/
make build TRACK=6.18            # Out-of-tree build (Image, dtb, modules)
make prepare TRACK=7.3           # Unpack linux-7.3.9 and apply patches/7.3/
make build TRACK=7.3             # Out-of-tree build for 7.3.9
```

## Upstream & Community References

- Base 6.18 `SP1PANGUXM` bring-up: https://github.com/GXDE-OS/linux-mainline-hisi-9000c
- Kirin 9000S / 9010 GPL vendor drivers:
  - https://github.com/SkipM4/android_kernel_huawei_allen
  - https://github.com/Hooo1941/kernel_huawei_hepburn
- Huawei QingYun L410 6.18 mainline architecture & headless test harness blueprint:
  - https://github.com/liuwang97/linux-l410
  - https://github.com/liuwang97/l410-mainline
- Userspace Wayland/EGL/GBM & Audio companions:
  - https://github.com/meanlint/maleoon910-wayland-compat
  - https://github.com/meanlint/kirin9000c-linux-audio
