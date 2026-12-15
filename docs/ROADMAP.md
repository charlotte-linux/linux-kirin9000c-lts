# W515x-B016 Mainline Roadmap (6.18.68 → 7.3.9)

## Phase 0 — Safe Headless Bring-up on `v6.18.68` (LTS Baseline)
- **Goal**: Cold-boot Linux 6.18.68 on W515x-B016 with zero serial cable, zero brick risk, and full crash observability.
- **Deliverables**:
  - `patches/6.18/`: Clean core subset of `GXDE-OS/linux-mainline-hisi-9000c` (excluding discrete AMD Oland patches `0010–0016`, `0019`, `0022`).
  - `dts/hisilicon/charlotte-w515x.dts`: W515x-B016 board DTS with complete `reserved-memory` (`no-map` regions from live DT), `ramoops` (`0x2fc40000`, 1 MiB, matching 5.10 layout), W515x CPU OPP tables (`418–1530 / 418–2150 / 1239–2487 MHz`), `pcie0` enabled (ASM1064 SATA), `pcie1` disabled (empty slot), `watchdog0` (`hisilicon,wdtv500` @ `0xff4e1000`).
  - `drivers/watchdog/charlotte-deadman.c`: Early `wdt_v500` deadman hardware watchdog (`charlotte_deadman=180`, `/sys/kernel/charlotte_deadman/timeout`).
  - `configs/00-base-arm64.fragment` + `configs/10-charlotte-core.fragment`: Btrfs + Zstd built-in, UFS + Charlotte HUF S, AHCI SATA, DWC3 + RTL8152 built-in, `PSTORE_RAM=y` + `PSTORE_CONSOLE=y`, KVM/namespaces.
  - Safe one-shot GRUB boot (`grubenv next_entry`) + automatic log capture & SSH reachability.
- **Exit Gate**:
  1. Boots 6.18.68, mounts Btrfs rootfs on Samsung UFS (`KLUEG4RHGB-B0E1`), enumerates SATA (`WDC WD10EARZ`), brings up RTL8153 Ethernet + SSH, exposes 12 logical CPUs (`arm64.nopauth`) + `charlotte-hv` up to 2.487 GHz.
  2. Verified `ramoops` log persistence in `/var/lib/systemd/pstore/console-ramoops-0` after reboot back to 5.10.
  3. Verified `wdt_v500` deadman disarm & clean fallback to 5.10.

## Phase 0.5 — Rebase Core Board Stack to Latest Mainline (`v7.3.9`)
- **Goal**: Port the proven Phase 0 patch set (~12 patches + `charlotte-deadman` + `charlotte-w515x.dts`) onto `v7.3.9`.
- **Exit Gate**: Exact parity with Phase 0 exit gate running `7.3.9-charlotte-w515x`. All subsequent phases are developed natively on `7.3.x`.

## Phase 1 — Shared FF-A Core Bus & SoC Peripherals (`v7.3.x`)
- **Goal**: Unlock all firmware-managed power domains, clocks, and low-speed buses.
- **Deliverables**:
  - `charlotte-ffa`: Shared FF-A direct-request transport to SP `0x8004` (bypassing SMCCC 1.2 version check).
  - `ip_regulator` (FF-A) + `clk-char-cs` (`0xffb85000` / `0xfb21b000` / `0xe8d01000` / `0xe93f0000`).
  - `i2c_v400` (`ff88b000..ff88f000`), `gpio_hiv500`, `pinctrl_v500`.
  - USB 3.0 SuperSpeed (`chip-combophy-mcu` + `chip-usb2-phy-t5`), `spmi` / PMIC RTC, SoC thermal sensors (`ipa_thermal` / FF-A), PC EC `echub` (`7-0038`: fan, thermal, RTC).
- **Exit Gate**:
  1. `i2cdetect` sees `4-002b` (LT9611UX), `3-0033` (hwcxext codec), `7-0038` (echub).
  2. Powering on `media1_subsys` + `vivobus` + `dsssubsys` via FF-A allows **safe MMIO reads of DPU (`0xe8800000`) and GPU (`0xe9fc0000`) with zero NoC SError**.
  3. RTL8153 negotiates 5 Gbps USB 3.0; thermal zones & fan respond normally.

## Phase 2 — Native Onboard HDMI Display (`hisi-dpu` Atomic DRM/KMS, `v7.3.x`)
- **Goal**: Cold-boot onboard HDMI (1080p60 / 4K) with fbcon and standard Wayland Atomic KMS.
- **Deliverables**:
  - Minimal clean Atomic DRM/KMS driver (`drivers/gpu/drm/hisilicon/charlotte/`), driver name `"hisi-dpu"`, `DRIVER_RENDER | DRIVER_GEM | DRIVER_MODESET | DRIVER_ATOMIC`.
  - DPU v700 online single/dual-plane composition + cmdlist (reference: `refs/hepburn/.../dkmd`).
  - MIPI DSI host (`dsi@E8800000`) + Lontium LT9611UX bridge (`4-002b`, IRQ `ff806000.gpio` line 6).
  - `DRM_IOCTL_HISI_GEM_CREATE (0xc0106440)` + standard PRIME `dma-buf` + valid `IN_FORMATS` (`DRM_FORMAT_MOD_LINEAR`).
- **Exit Gate**:
  1. Cold boot lights up HDMI-A-1 with scrolling `fbcon` and EDID mode detection.
  2. `modetest` / Weston / KDE Plasma 6 Wayland (llvmpipe) renders smoothly with VBlank pageflip.

## Phase 3 — Maleoon 910 GPU 3D Hardware Acceleration (`hvgr` v200 KMD, `v7.3.x`)
- **Goal**: Full zero-copy Maleoon 910 GLES 3.2 / Vulkan acceleration on Fedora 45 KDE Plasma 6 Wayland.
- **Deliverables**:
  - Port `drivers/gpu/hisi/kmd/` (`hvgr_v200` + `platform/p0000301` + `hvgr_ffa`) from `refs/hepburn` to `v7.3.x`, preserving `/dev/hvgr0` ioctl ABI.
  - Wire `hvgr` dma-buf import with `hisi-dpu` GEM objects (CMA initially, SMMUv3 `mm_smmuv3` for scattered buffers if needed).
  - Verify direct compatibility with `maleoon910-wayland-compat` (`libEGL_maleoon910.so.0`, `hisi-dpu_gbm.so`).
- **Exit Gate**:
  1. `HVGR_IOCTL_VERSION` returns `gpu_id=0x10001000`, `gpc_nums=3`.
  2. `eglinfo -p wayland` reports `Maleoon 910`; KDE Plasma 6 Wayland + Firefox/Qt6/Flatpak run hardware-accelerated with zero corruption or GPU hangs.

## Phase 4 — Onboard Audio & Daily-Driver Polish (`v7.3.x`)
- **Goal**: Complete daily-driver usability on W515x-B016.
- **Deliverables**:
  - Port `analog_less_machine`, `asp_codec_codecless`, `asp_dmac`, `asp_hdmi_dma`, `hwcxext_codec_pc` (paired with `kirin9000c-linux-audio` ACP profiles).
  - PSCI `cpuidle` states, `s2idle` / suspend verification, optional second output (`dp_ctrl` / VGA-1), optional VDEC stateless V4L2 exploration.
