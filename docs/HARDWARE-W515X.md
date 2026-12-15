# HUAWEI QingYun W515x-B016 (`SP1PANGUXM`) Hardware Map

Verified directly from live hardware running Kylin `5.10.97-33-9000c` + Fedora 45 KDE Plasma 6 on 2026-12-15.

## System Identity
- **Product**: `HUAWEI QingYun W515x-B016` (`W515x`)
- **Mainboard**: `SP1PANGUXM` (same board family as `QHW-100 / SP1PANGUXM`)
- **Firmware**: Byosoft UEFI `1.00.16` (boots UEFI + Device Tree, no ACPI)
- **SoC**: HiSilicon Kirin 9000C (`compatible = "hisilicon,charlotte"`)
  - Cluster 0 (CPUs 0–3): 4× Cortex-A510, 418–1530 MHz (1T/core)
  - Cluster 1 (CPUs 4–9): 3× TaiShan-v120, 418–2150 MHz (2T/core SMT)
  - Cluster 2 (CPUs 10–11): 1× TaiShan-v120, 1239–2487 MHz (2T/core SMT; DT also lists 2620 MHz)
  - **Note**: Boot cluster advertises PAC while secondary TaiShan cores do not → requires `arm64.nopauth` on mainline kernels.
- **Memory**: 8 GiB RAM (7.3 GiB usable after firmware `reserved-memory`)

## Storage & PCIe
- **UFS (`fa500000.ufs`, `hisilicon,hufs`)**: Samsung `KLUEG4RHGB-B0E1` (256 GB)
  - `sda`/`sdb` (4M boot LUNs), `sdc` (480M, 43 firmware partitions), `sdd` (237.9G: `sdd1` 512M EFI `UUID=0B88-E02B`, `sdd2` 8G swap, `sdd3` 106.4G Kylin, `sdd4` 122.9G Fedora 45 Btrfs `zstd:1`)
  - Reg windows: `0xfa500000`, `0xfa3fd000`, `0xfa400000`, `0xfa58a000`, `0xfb8c3000`
  - IRQs: GIC SPI 134 (hub), SPI 120–127 (per-core queues 0–7)
- **PCIe0 (`f8000000.pci`)**: `19e5:36b0` → ASMedia `1b21:1064` (ASM1064 SATA AHCI)
  - Drives `sde` (`WDC WD10EARZ-22C5XB0` 1TB) and `sr0` (`ASUS SDRW-08U1MT`)
- **PCIe1 (`edc00000.pci`)**: Empty on stock W515x-B016

## USB & Network
- **USB (`efc00000.hisi_usb` / `dwc3` + `xhci`)**:
  - `chip-combophy-mcu` + `usb2-phy-t5` (5 Gbps / 10 Gbps SuperSpeed)
  - Realtek RTS5411 USB 2.0/3.0 hub tree
  - Realtek RTL8153 Gigabit USB Ethernet (`0bda:8153`, mainline `r8152`, interface `enu1u1`)

## Display Pipeline (Verified from Live DT & Sysfs)
- **DRM Platform Device**: `/dpu_drm` (`hisi-dpu-drm`), registers `/dev/dri/card0` + `/dev/dri/renderD128` (`driver->name = "hisi-dpu"`)
- **HDMI-A-1 (Primary)**:
  ```text
  DPU v700 (0xe8800000) -> MIPI DSI (/dsi@E8800000/ports/port@1/endpoint@0)
                        -> Lontium LT9611UX (I2C4 0xff88d000 @ 0x2b, driver mipi2hdmi,
                           compatible="lt,lt9611ux", dsi-bit-clk=0x1c0, IRQ ff806000.gpio line 6)
                        -> HDMI-A-1
  ```
- **VGA-1 (Secondary)**: `dp_connector_manager` (`0xe8900000`, `dp_ctrl@0/1`) + `dpu_dp_panel` (`0xefa71000`, HPD `fb232000.gpio` line 18)
- **Power & Clocks**: Controlled via FF-A SP `0x8004` (`CONFIG_IP_REGULATOR_SUPPORT_FFA=y`, `CONFIG_CLOCK_SUPPORT_FFA=y`, `CONFIG_DPU_FFA_SUPPORT=y`). Reading `0xe8800000` before FF-A power-on triggers an asynchronous NoC SError (`AP_S_NOC`).

## GPU (Maleoon 910)
- **Node**: `hvgr@E9FC0000` (`e9fc0000.hvgr`), IRQs GICv3 583/584/585/659/660
- **KMD**: `hvgr` v200 (`CONFIG_HVGR_V2XX=y`, `CONFIG_HVGR_PLATFORM_NAME="p0000301"`)
- **Live `HVGR_IOCTL_VERSION` Probe**: `gpu_id=0x10001000`, `gpu_version=0x18`, `gpc_present=0x7` (3 GPCs), `l2_features=0x09120206`, `mmu_features=0x00002830`, `thread_features=0x00440000`

## Audio
- **Card 0**: `analog-less-machine-card` (`analog_less_machine.c`)
- **Controllers**: `asp_cfg@faB4e000`, `asp_codec_codecless@FAB52000`, `asp_dmac@faB4b000` (IRQ GICv3 36), `asp_hdmi_dmac@faB4E400`, `hifi-base@2da00000` (preloaded by firmware)
- **External Codec**: `3-0033: hwcxext_codec_v1` (I2C3 `0xff88c000`)

## Low-Speed Buses, EC, Watchdog & Debug
- **I2C (`i2c_v400_master`)**: `ff88b000..ff88f000` (I2C2/3/4/6/7, GICv3 388–392)
  - I2C3 `0x33`: `hwcxext_codec_v1`
  - I2C4 `0x2b`: `lt9611ux` (MIPI-to-HDMI bridge)
  - I2C7 `0x38`: `echub_i2c` (Huawei PC EC: fan, thermal, RTC, muteled)
- **GPIO / Pinctrl**: `gpio_hiv500`, `pinctrl_v500`
- **SPMI / PMIC**: `fb210000.spmi` (`pmic@0` Hi6563v200 / 21v900: regulators, RTC, ponkey)
- **SMMUv3**: `e8d03000.smmuv3_media1`, `e9380000.smmuv3_media2`, `ee200000.smmuv3_hsdt0`, `e5fc0000.smmuv3_davici`
- **Hardware Watchdog**: `/watchdog0` (`hisilicon,wdtv500` @ `0xff4e1000`, 32.768 kHz, `default-timeout=24s`)
- **Pstore / Ramoops**: `0x2fc40000`, size `0x100000` (1 MiB): `console-size=0x80000` (512 KiB), `record-size=0x20000`, `pmsg-size=0x20000`, `ecc-size=0`, `dump-oops=1`. Already archived automatically by `systemd-pstore` into `/var/lib/systemd/pstore/`.
