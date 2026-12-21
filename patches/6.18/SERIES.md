# Patch Series — Linux 6.18 LTS (`v6.18.68`)

Phase 0 golden baseline for **HUAWEI QingYun W515x-B016** (`SP1PANGUXM`) headless bring-up & safety loop.
Applies cleanly via `git am` on top of upstream `v6.18.68`.

| # | Subject | Origin |
| :--- | :--- | :--- |
| `0001` | `arm64: dts: hisilicon: add QHW-100 (charlotte) board support` | GXDE-OS `0001` |
| `0002` | `tty: serial: add uart_v500 serial console driver` | GXDE-OS `0002` |
| `0003` | `ufs: core: add HUF S per-core queue support for charlotte` | GXDE-OS `0004` |
| `0004` | `ufs: host: add ufshcd-charlotte variant driver` | GXDE-OS `0005` |
| `0005` | `ufs: charlotte: negotiate HS-G4 through the private UniPro window` | GXDE-OS `0006` |
| `0006` | `pci: dwc: add charlotte PCIe host support` | GXDE-OS `0007` |
| `0007` | `arm64: dts: charlotte: enable PCIe1 with a 64-bit BAR window` | GXDE-OS `0008` |
| `0008` | `pci: dwc: charlotte: release PCIe1 through the platdrv FF-A partition` | GXDE-OS `0009` |
| `0009` | `cpufreq: charlotte: add hw_vote based CPUFreq support` | GXDE-OS `0017` |
| `0010` | `arm64: dts: charlotte: split the PCIe1 windows` | GXDE-OS `0018` |
| `0011` | `pci: dwc: charlotte: fix inbound windows and bar0` | GXDE-OS `0020` |
| `0012` | `usb: dwc3: of-simple: add charlotte compatible` | GXDE-OS `0021` |
| `0013` | `arm64: dts: hisilicon: add HUAWEI QingYun W515x-B016 (charlotte) board` | Local (Phase 0) |
| `0014` | `watchdog: add HiSilicon Kirin 9000C WDT V500 deadman driver` | Local (Phase 0) |
| `0015` | `ufs: charlotte: adapt pwr_change_notify to 6.18.68 variant_ops API` | Local (Phase 0) |
| `0016` | `efi/libstub: charlotte: preserve GOP across ExitBootServices` | Local (Phase 0) |
| `0017` | `pci: charlotte: fix 32 GiB inbound iATU window and enable FF-A TBU bypass on rc0` | Local (Phase 0) |
| `0018` | `firmware: add HiSilicon Kirin 9000C direct FF-A transport (SP 0x8004)` | Local (Phase 1) |
| `0019` | `pci: charlotte: use shared FF-A/gpiod and stabilize Gen3 link training` | Local (Phase 1) |
| `0020` | `soc: charlotte: add FF-A IP regulators and CRGPERI peripheral clocks` | Local (Phase 1) |
| `0021` | `gpio/i2c: charlotte: add HiV500 GPIO and I2C v400 master drivers` | Local (Phase 1) |
| `0022` | `platform/thermal/dts: charlotte: add EC hub, on-die Tsense, and W515x Phase 1 DT` | Local (Phase 1) |
| `0023` | `pci: charlotte: pulse POR_N on warm reboot and restrict FF-A release to rc1` | Local (Phase 1) |
| `0024` | `watchdog: charlotte-deadman: add PSCI warm soft_reboot beacon` | Local (Phase 1) |
| `0025` | `pci: charlotte: force inbound iATU setup via link_up and drop POR_N assert` | Local (Phase 1) |
| `0026` | `drm/hisilicon: charlotte: add DPU v700 Atomic DRM/KMS driver (hisi-dpu)` | Local (Phase 2A) |
| `0027` | `drm/charlotte & watchdog: move soft_reboot to arch_initcall and defer DPU MMIO to staged sysfs probe` | Local (Phase 2A) |
| `0028` | `pci: charlotte: wait for Gen3 link stabilization in clt_start_link` | Local (Phase 1) |
| `0029` | `drm/charlotte: enable fbdev DMA ops, Scene 0 snapshot, and live 60Hz VSYNC IRQ` | Local (Phase 2B) |
| `0030` | `arm64: dts: hisilicon: charlotte-w515x: add Maleoon 910 GPU (hvgr@e9fc0000) node` | Local (Phase 3) |
| `0031` | `drm/charlotte: use drm_crtc_vblank_get/put in probe_stage to preserve vblank refcount` | Local (Phase 2B) |
| `0032` | `watchdog: charlotte-deadman: dump D-state tasks and panic on soft_reboot timeout` | Local (Phase 0/Hardening) |
| `0033` | `drm/charlotte: optimize shadow_blit with cached linear read (100x faster) and add hw_direct sysfs` | Local (Phase 2B/Perf) |
| `0034` | `regulator: charlotte: skip busy enabled rails in self_test to avoid cutting live GPU power` | Local (Phase 3/Safety) |
| `0035` | `drm/charlotte: add 64-bit ABGR/XBGR R<->B swap and VSYNC-synced tear-free 60Hz blit` | Local (Phase 2B/Color+VSYNC) |
| `0036` | `drm/charlotte: move dma_sync_single_for_cpu before VSYNC wait and expose blit/sync latency` | Local (Phase 2B/Tear-Free) |
| `0037` | `drm/charlotte: implement DPU v700 DACC cmdlist zero-copy flip engine and live cmdlist self-test` | Local (Phase 2C/Zero-Copy) |
| `0038` | `drm/charlotte: clone UEFI reg cmdlist without fastboot debug bit, add VACT0_START sync and default direct-cmdlist` | Local (Phase 2C/Sync) |
| `0039` | `drm/charlotte: force opaque XBGR8888/XRGB8888 on primary plane to eliminate OV alpha blending artifact` | Local (Phase 2C/Alpha) |
| `0040` | `pci: charlotte: clear LTSSM before PHY init and retry PERST# on warm-reboot link stall` | Local (Phase 4/SATA) |
| `0041` | `pci: charlotte: add PCIe0 power-gpios, clean shutdown teardown, and sysfs diag` | Local (Phase 4/SATA) |
| `0042` | `pci: charlotte: enable FF-A TBU bypass on PCIe0 (rc0) for ASM1064 SATA DMA` | Local (Phase 4/SATA) |
| `0043` | `pci: charlotte: force Gen3 speed retrain before PCI enumeration to prevent mid-probe BAR wipe` | Local (Phase 4/SATA) |
| `0044` | `ASoC: hisilicon: add Kirin 9000C W515x ASP DMAC/AXI2TDM, Conexant CX11880 codec, and machine drivers` | Local (Phase 4B/Audio) |
| `0045` | `pci: charlotte: add deferred link-up poll and PCI bus auto-rescan for slow ASM1064 wake` | Local (Phase 4C/SATA) |
| `0046` | `drm/charlotte: read real HDMI EDID from DT-configured LT9611UX bridge` | Local (Phase 4D/HDMI) |
| `0047` | `efi/libstub: charlotte: quiesce onboard xHCI DMA after ExitBootServices` | Local (Phase 4D/Hardening) |
| `0048` | `pci: charlotte: extend deferred ASM1064 link-up rescan poll to 120s` | Local (Phase 4D/SATA) |
| `0049` | `usb: dwc3 & xhci-plat: honor wakeup-source, IRQ wake, and level-IRQ storm guard for s2idle` | Local (Phase 4E/PM) |
| `0050` | `scsi: ufs: charlotte: default rpm_lvl/spm_lvl to UFS_PM_LVL_0 for s2idle` | Local (Phase 4E/PM) |
| `0051` | `pci: charlotte: mask correctable AER RxErr on root port` | Local (Phase 4E/PM) |
| `0052` | `drm/charlotte: control LT9611UX HDMI output on CRTC DPMS and s2idle` | Local (Phase 4E/PM) |
| `0053` | `scsi: ufs: charlotte: wire hibernation freeze/thaw/restore and HUF S per-core queue restore` | Local (Phase 4E/Hibernate) |
| `0054` | `drm/charlotte: add S4 hibernation freeze/thaw/restore callbacks for VSYNC IRQ and HDMI` | Local (Phase 4E/Hibernate) |
| `0055` | `pci: charlotte: power-cycle and restore PCIe RC across S4 hibernation` | Local (Phase 4E/Hibernate) |
| `0056` | `regulator/asoc: charlotte: restore FF-A IP power domains and ASP audio hardware on S4 resume` | Local (Phase 4E/Hibernate) |
| `0057` | `pci: charlotte: use kphy v1 init table and full rc0 oe/ie config` | Local (Phase 4E/Hibernate) |
| `0058` | `ASoC: hisilicon: standardize charlotte audio as dual-card ALSA without external ACP` | Local (Phase 4F/Audio) |
| `0059` | `thermal/platform/dts: charlotte: wire OF thermal cooling loop and probe EC hwmon channels` | Local (Phase 5/Std) |
| `0060` | `cpufreq/dts: charlotte: block cpufreq-dt conflict and enable EAS Energy Model` | Local (Phase 5/Std) |
| `0061` | `watchdog: charlotte-deadman: register standard Linux /dev/watchdog0 device` | Local (Phase 5/Std) |
| `0062` | `ASoC: hisilicon: charlotte-asp: track DMAC errors in diag and quiet probe noise` | Local (Phase 5/Std) |
| `0063` | `thermal/dts: charlotte: expose tsens hwmon sysfs and relax idle polling to 2s` | Local (Phase 5/Std) |
| `0064` | `drm/charlotte: decouple render-node offscreen GEM from CMA using shmem and add debugfs` | Local (Phase 5/DRM) |
| `0065` | `drm/charlotte: split LT9611UX into standalone drm_bridge with HPD polling` | Local (Phase 5/DRM) |
| `0066` | `drm/charlotte: clean and invalidate shmem pages on arm64 to prevent HEBC corruption` | Local (Phase 5/DRM) |

Intentionally omitted from `GXDE-OS/linux-mainline-hisi-9000c`:
- `0003` (`dss-power-probe` raw-SMC SError diagnostic; replaced by FF-A in Phase 1)
- `0010`–`0016`, `0019` (external AMD Oland PCIe1 dGPU workarounds)
- `0022` (GXDE Debian `builddeb` packaging hook)
