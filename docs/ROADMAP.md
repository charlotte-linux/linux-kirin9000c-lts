# Roadmap

记录 `linux-kirin9000c-lts` 在麒麟 9000C（`charlotte`）上的阶段进展与后续计划。

## 已完成（Linux 6.18.68 LTS）

- **Phase 0 — 无串口安全启动基线**
  - 完成 W515x-B016 设备树、`ramoops`（`0x2fc40000`）日志留存、WDT V500 看门狗与软重启兜底、`ExitBootServices` GOP 保护与 xHCI DMA 停机加固。
  - 打通 UFS HS-G4、Btrfs 根分区、USB 3.0、RTL8153 网卡与 12 核 `hw_vote` CPU 调频。
- **Phase 1 — FF-A 平台总线与板级外设**
  - 完成 SP `0x8004` FF-A 直接通信、IP 电源域 Regulator、CRGPERI 时钟、HiV500 GPIO、I2C v400、EC Hub（RTC/风扇/NTC）与片上 Tsense 温控。
- **Phase 2 — 板载 DPU v700 原生 DRM/KMS**
  - 实现 `hisi-dpu` Atomic DRM/KMS、`DRM_IOCTL_HISI_GEM_CREATE` + PRIME DMA-BUF、DACC cmdlist 零拷贝 60Hz VSYNC 翻页与设备树驱动的 LT9611UX 真实 HDMI EDID 读取。
- **Phase 3 — Maleoon 910 GPU 加速**
  - 将 `hvgr_kmd` 拆分到独立仓库 `kirin9000c-hvgr-dkms`，打通 GLES 3.2、B250 Vulkan 软队列 ABI 与 `279–750 MHz` 动态调频。
- **Phase 4 — 板载 SATA、声卡与日用调优**
  - 打通 PCIe0 ASM1064 SATA（FF-A TBU bypass、Gen3 重训、延迟重扫）。
  - 移植 ASP DMAC/AXI2TDM 与 Conexant CX11880 声卡驱动。
  - 补齐 300 Hz、`PREEMPT_DYNAMIC`、MGLRU、ZSWAP（zstd）、BTF + `sched_ext`、PPP/PPPoE、768 MiB 默认 CMA。

## 后续方向

1. **多机型设备树拆分**：将 `charlotte-w515x.dts` 中的主板电路抽离为 `charlotte-sp1panguxm.dtsi`，方便接入 W585x、L540 等其他麒麟 9000C 机型。
2. **DPU 显存分配优化**：探索仅对扫描输出（scanout）缓冲使用连续 CMA，普通离屏 GEM 缓冲改走 shmem/SMMU 以进一步降低低端内存占用。
3. **电源管理**：验证 `cpuidle` 深度休眠与 S3 挂起/唤醒链路。
4. **声卡实测**：在接入 3.5mm 耳机/音箱及 HDMI 音频回放后进一步核对音频路由与时钟稳定性。
5. **后续 LTS 跟踪**：随上游 6.18.y 稳定版定期同步升级。
