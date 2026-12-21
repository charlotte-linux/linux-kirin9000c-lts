# Roadmap

记录 `linux-kirin9000c-lts` 在麒麟 9000C（`charlotte`）上的阶段进展与后续计划。

## 已完成（Linux 6.18.68 LTS）

- **Phase 0 — 无串口安全启动基线**
  - 完成 W515x-B016 设备树、`ramoops`（`0x2fc40000`）日志留存、WDT V500 看门狗与软重启兜底、`ExitBootServices` GOP 保护与 xHCI DMA 停机加固。
  - 打通 UFS HS-G4、Btrfs 根分区、USB 3.0、RTL8153 网卡与 12 核 `hw_vote` CPU 调频。
- **Phase 1 — FF-A 平台总线与板级外设**
  - 完成 SP `0x8004` FF-A 直接通信、IP 电源域 Regulator、CRGPERI 时钟、HiV500 GPIO、I2C v400、EC Hub（RTC / 可选 hwmon 通道探测）与片上 Tsense 温控。
- **Phase 2 — 板载 DPU v700 原生 DRM/KMS**
  - 实现 `hisi-dpu` Atomic DRM/KMS、`DRM_IOCTL_HISI_GEM_CREATE` + PRIME DMA-BUF 与 DACC cmdlist 零拷贝 60Hz VSYNC 翻页。
  - 拆分独立的 `charlotte-lt9611ux` I2C `drm_bridge` 驱动（真实 HDMI EDID、HPD 轮询、DPMS / s2idle / S4 灭屏亮屏）。
  - 实现扫描输出（CMA）与离屏渲染缓冲（`drm_gem_shmem` + arm64 PoC cache 同步）解耦，CMA 实测占用降至 ~36 MiB。
- **Phase 3 — Maleoon 910 GPU 加速**
  - 将 `hvgr_kmd` 拆分到独立仓库 `kirin9000c-hvgr-dkms`，打通 GLES 3.2、B250 Vulkan 软队列 ABI、`279–750 MHz` 动态调频与 OF thermal cooling。
- **Phase 4 — 板载 SATA、标准声卡、电源管理与内核标准化**
  - 打通 PCIe0 ASM1064 SATA（`kphy v1` 初始化表、FF-A TBU bypass、Gen3 x1 建链与 S4 冷启恢复）。
  - 重构 ASP + CX11880 为上游标准双声卡布局（`charlotte-analog` / `charlotte-hdmi`），彻底移除对外部 `kirin9000c-linux-audio` 的依赖。
  - 完成 `s2idle` 睡眠与 S4 休眠到磁盘全链路验证。
  - 完成标准 OF `thermal-zones` 温控闭环、EAS Energy Model、标准 `/dev/watchdog0`、软硬死锁检测、UFS peer DME 超时消除，并将 66 个历史补丁按子系统收敛为 16 个干净补丁。
  - 补齐 300 Hz、`PREEMPT_DYNAMIC`、MGLRU、ZSWAP（zstd）、BTF + `sched_ext`、PPP/PPPoE、256 MiB 默认 CMA。

## 后续方向

1. **多机型设备树拆分**：将 `charlotte-w515x.dts` 中的主板电路按需抽离，方便接入 W585x、L540 等其他麒麟 9000C 设备（含笔记本面板、背光与电池管理）。
2. **声卡实测**：在接入 3.5mm 耳机/音箱及 HDMI 音频回放后进一步核对音频路由与时钟稳定性。
3. **动态 DSI PLL 模式切换（按需）**：在有多分辨率热插拔或动态切刷新率需求时再补齐 DSI0 PHY + LT9611UX 全链路重编程。
4. **后续 LTS 跟踪**：随上游 6.18.y 稳定版定期同步升级。
