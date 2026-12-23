# Linux 6.18 LTS Patch Series (`v6.18.68`)

本目录维护基于上游 `v6.18.68` 的按子系统归并补丁栈（由 `make prepare TRACK=6.18` 通过 `git am --3way` 顺序应用）。

早期 `0001`–`0066` 增量开发补丁已按子系统收敛为以下 **16 个干净补丁**，同时清除了历史残留的未引用文件。

| 序号 | 补丁 | 涵盖范围 |
| :--- | :--- | :--- |
| `0001` | `efi/arm64: honor kirin.keep_gop to preserve UEFI GOP scanout` | `drivers/firmware/efi/libstub/fdt.c`（保留 UEFI GOP 显存与帧缓冲信息） |
| `0002` | `tty: serial: add HiSilicon UART V500 earlycon and serial driver` | `uart-v500` 串口与 earlycon |
| `0003` | `firmware/regulator: charlotte: add FF-A 1.0 transport and IP power domains` | SP `0x8004` FF-A 传输层与 IP 电源域 Regulator（含 S4 恢复） |
| `0004` | `clk: hisilicon: add Kirin 9000C (charlotte) clock controller` | CRGPERI / SCTRL 时钟控制器 |
| `0005` | `gpio: add HiSilicon GPIO V500 driver for Kirin 9000C` | HiV500 GPIO 控制器 |
| `0006` | `i2c: busses: add HiSilicon Kirin 9000C I2C v400 controller driver` | I2C v400 总线控制器 |
| `0007` | `platform/arm64: add charlotte EC hub RTC and hwmon driver` | EC Hub（RTC 及动态探测可选风扇/NTC hwmon 通道） |
| `0008` | `watchdog: add Kirin 9000C WDT V500 driver and deadman timer` | 标准 `/dev/watchdog0`（WDT V500）与无串口安全启动兜底 |
| `0009` | `thermal: add Kirin 9000C charlotte-tsens driver with OF cooling and hwmon` | 片上 7 路 Tsense 温度传感器、标准 OF thermal-zone 与 hwmon sysfs |
| `0010` | `cpufreq: add Kirin 9000C hw-vote cpufreq driver and block cpufreq-dt conflict` | 三丛集 `hw_vote` CPUFreq、EAS Energy Model 及屏蔽 `cpufreq-dt` 冲突 |
| `0011` | `ufs: charlotte: add HUF S per-core queues, UniPro window, and S4 restore` | HUF-S 每核队列、私有 UniPro 窗口 HS-G4 协商、快速拒绝不支持的 peer DME 与 S4 恢复 |
| `0012` | `usb: dwc3/xhci: add Kirin 9000C USB3 host and no-dma-mask quirk` | DWC3 / xHCI 主机与 `ExitBootServices` 后 DMA 停机加固 |
| `0013` | `PCI: dwc: add Kirin 9000C charlotte PCIe RC driver with S4 power-cycle` | PCIe0 RC、`kphy v1` 初始化表、FF-A TBU bypass 与 S4 冷启重训 |
| `0014` | `drm/hisilicon: add Kirin 9000C DPU DRM/KMS and standalone LT9611UX bridge` | DPU v700 Atomic DRM/KMS、动态 DSI0 CDPHY PLL 模式切换（含 `htotal` 校验 1-port 预设）、离屏 shmem GEM 与独立 LT9611UX `drm_bridge`（EDID / HPD / DPMS / s2idle / S4 及 `fw=0x42` 易失寄存器接管） |
| `0015` | `ASoC: hisilicon: add Kirin 9000C ASP dual-card audio and HWCXEXT codec` | ASP DMAC/AXI2TDM、标准双声卡（`charlotte-analog` / `charlotte-hdmi`）与 CX11880 Codec |
| `0016` | `arm64: dts: hisilicon: add Kirin 9000C SoC and W515x board device trees` | `charlotte.dtsi`、`charlotte-9000c.dts` 与 `charlotte-w515x.dts`（含 `arm,armv8-pmuv3` PPI 7、OF thermal-zones、OPP 能耗模型与 `hisilicon,edid-bridge`） |
