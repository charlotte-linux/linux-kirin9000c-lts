# linux-kirin9000c-lts

适用于海思麒麟 9000C（SoC 代号 `charlotte`）PC 主板的主线 Linux 6.18 LTS 内核补丁集与构建工程。

目前主力验证平台为 **华为擎云 W515x-B016**（主板 `SP1PANGUXM`，Byosoft UEFI 1.00.16，Fedora 45 / KDE Plasma 6 Wayland），无需外接独立显卡，也无需 USB-TTL 串口线即可在板载 HDMI 与 Maleoon 910 GPU 上日常使用。

> 本项目为非官方社区移植（GPL-2.0-only），与华为及海思无关联。仓库仅包含内核补丁、设备树、配置片段与构建脚本，不含任何闭源固件或用户态驱动。

## 硬件支持现状（W515x-B016 / Linux 6.18.68）

| 子系统 | 状态 | 说明 |
| :--- | :--- | :--- |
| CPU / 调频 / KVM | 可用 | 12 核三丛集（418–1530 / 418–2150 / 1239–2487 MHz），`hw_vote` 调频 + Energy Model，`schedutil` / `sched_ext`；已启用 `arm,armv8-pmuv3`（PPI 7）与 `KVM_CAP_ARM_PMU_V3`，实测原生 KVM 启动 Windows 11 ARM64 |
| 板载显示（DPU v700 + HDMI） | 可用 | 原生 Atomic DRM/KMS（`hisi-dpu`），DACC cmdlist 零拷贝翻页，离屏 GEM 走 `drm_gem_shmem`（省下 CMA），动态 DSI0 CDPHY PLL 多分辨率/刷新率切换（50/60/75 Hz），独立 `charlotte-lt9611ux` `drm_bridge` 读取真实 EDID/HPD 并支持原生锁相及易失寄存器自动接管（不刷 Flash） |
| GPU（Maleoon 910） | 可用 | 配合 [kirin9000c-hvgr-dkms](https://github.com/charlotte-linux/kirin9000c-hvgr-dkms) 与 [maleoon910-wayland-compat](https://github.com/charlotte-linux/maleoon910-wayland-compat)，支持 GLES 3.2 / Vulkan 1.2 / 279–750 MHz 调频与 OF thermal 温控 |
| UFS 闪存 | 可用 | 三星 HUF-S 每核队列 + HS-G4，支持 Btrfs / ext4 与 S4 恢复 |
| PCIe0 板载 SATA（ASM1064） | 可用 | 支持 3.5" SATA 硬盘与光驱，采用原厂 `kphy v1` PHY 初始化表，开机与 S4 恢复直接锁定 Gen3 x1 |
| USB 3.0 与有线网卡 | 可用 | DWC3 / xHCI + RTL8153 千兆网卡，含 `ExitBootServices` 后 xHCI DMA 停机加固 |
| 平台总线与监控 | 可用 | FF-A 电源域（SP `0x8004`）、CRGPERI 时钟、HiV500 GPIO、I2C v400、EC Hub（RTC/可选 hwmon）、片上 7 路 Tsense 温控闭环、标准 `/dev/watchdog0` |
| 板载声卡（ASP + CX11880） | 已注册 | 标准双声卡布局（`charlotte-analog` + `charlotte-hdmi`）与上游 ALSA 控件/Jack 命名，原生对接 PipeWire/PulseAudio，无需 `kirin9000c-linux-audio`（尚未接音箱实测出声，DMAC 数据通路待后续带音频设备联调） |
| 网络与桌面特性 | 可用 | `300 Hz`、`PREEMPT_DYNAMIC`、MGLRU、ZSWAP（zstd）、BTF + `sched_ext`、PPP/PPPoE、WireGuard、NTFS3、Landlock、默认 256 MiB CMA |
| 睡眠与休眠（`s2idle` / S4） | 可用 | 睡眠支持 LT9611UX 自动灭屏与 USB 键鼠唤醒；S4 休眠到磁盘冷启恢复 UFS、GPU、HDMI、音频与 PCIe0 SATA 全链路正常 |

## 仓库结构

```text
.github/       GitHub Actions 自动构建 RPM / DEB / Arch 安装包（内含 BTF 匹配的 hvgr_kmd.ko）
configs/       按阶段拆分的 Kconfig 片段（00-base ~ 40-arch-desktop）
packaging/     跨发行版打包脚本（RPM / DEB / Arch）与 GRUB devicetree 生成钩子
patches/6.18/  基于上游 v6.18.68 的按子系统归并补丁栈（0001–0016，详见 SERIES.md）
scripts/       依赖检查、源码下载、打补丁、编译与安装脚本
docs/          硬件测绘记录、Maleoon 910 ABI 笔记与适配日志
```

内核源码解压与编译输出默认放在 `build/`、`out/` 及上级 `../tarballs/`，均已忽略不进入 Git 历史。

## 直接安装预编译包（GitHub Releases）

仓库已接入 GitHub Actions（原生 ARM64 Runner `ubuntu-24.04-arm`），在推送 `v*` 标签或手动触发 workflow 时自动构建内核并同步编译 BTF 匹配的 `hvgr_kmd.ko`，打包为三套发行版安装包（不含闭源固件 `jmcp_riscv_cf.bin`，均自带 `/etc/grub.d/42_kirin9000c_lts` 自动生成含 `devicetree` 的 GRUB 项）：

- **Fedora / RHEL**：`sudo dnf install --nogpgcheck linux-kirin9000c-lts-*.aarch64.rpm`
- **Debian / Ubuntu / Kylin**：`sudo apt install ./linux-kirin9000c-lts_*_arm64.deb`
- **Arch Linux ARM**：`sudo pacman -U linux-kirin9000c-lts-*-aarch64.pkg.tar.zst`

> **安装后注意事项：**
> 1. 为避免误改双系统原厂 GRUB，软件包**不会**自动刷新 `grub.cfg`，而是安装了 `/etc/grub.d/42_kirin9000c_lts` 钩子（排在原厂项之后，不抢占默认项）。单系统安装后请手动执行一次对应的 GRUB 刷新命令：
>    - Fedora：`sudo grub2-mkconfig -o /boot/grub2/grub.cfg`
>    - Debian / Ubuntu / Kylin：`sudo update-grub`
>    - Arch Linux：`sudo grub-mkconfig -o /boot/grub/grub.cfg`
>    - 双系统用户建议使用 [kirin9000c-boot-harness](https://github.com/charlotte-linux/kirin9000c-boot-harness) 写入独立的 `custom.cfg`。
> 2. 包内已包含 BTF 匹配的 `hvgr_kmd.ko`，不含闭源固件 `jmcp_riscv_cf.bin`；安装 [maleoon910-wayland-compat](https://github.com/charlotte-linux/maleoon910-wayland-compat) 时会自动从本机原厂分区提取并安装到 `/vendor/firmware/` 与 `/lib/firmware/`。

本地编译完成后也可以一键打包全部三种格式到 `dist/`：

```bash
make packages HVGR_KO=../kirin9000c-hvgr-dkms/hvgr_kmd.ko
```

## 编译方式

在 aarch64 主机上需要 `gcc`、`make`、`bc`、`bison`、`flex`、`dtc`、`pahole`（`dwarves`，用于 BTF 与 `sched_ext`）、`openssl-devel`、`elfutils-libelf-devel`。

```bash
make check-deps
make prepare TRACK=6.18           # 下载 v6.18.68 并按序应用 patches/6.18/
make build   TRACK=6.18           # 合并 configs/*.fragment 并编译 Image、DTB 与模块
sudo make install TRACK=6.18      # 安装到 /boot、/lib/modules 并自动生成 initramfs
```

`make install` 支持通过环境变量自定义行为：
- `BOOT_DIR=/boot/kirin-mainline`：自定义内核与 DTB 安装目录（默认 `/boot`）
- `DTB=charlotte-w515x.dtb`：选择打包的板级设备树
- `UPDATE_GRUB=1`：安装后同步刷新系统 GRUB 配置（双系统场景默认关闭以免覆盖原厂 GRUB）

编译产物会归档到 `out/6.18/`，包含：
- `vmlinuz-6.18.68-kirin9000c-lts`
- `dtb-6.18.68-kirin9000c-lts`
- `modules/lib/modules/6.18.68-kirin9000c-lts/`

如果修改了 `configs/*.fragment`，重新生成 `.config` 并增量编译：

```bash
RECONFIG=1 make build TRACK=6.18
```

## 配套项目

内核仓库本身保持纯净，GPU 模块、安全引导和用户态图形栈拆分为独立仓库维护：

- **GPU 内核模块**：[charlotte-linux/kirin9000c-hvgr-dkms](https://github.com/charlotte-linux/kirin9000c-hvgr-dkms) — Maleoon 910 `hvgr_kmd`（含 B250 Vulkan 队列 ABI 与动态调频）
- **无串口安全引导**：[charlotte-linux/kirin9000c-boot-harness](https://github.com/charlotte-linux/kirin9000c-boot-harness) — 基于 FAT32 `grubenv` 的单次试启动、日志抓取与 IRQ/UFS 调优
- **Wayland 图形兼容层**：[charlotte-linux/maleoon910-wayland-compat](https://github.com/charlotte-linux/maleoon910-wayland-compat) — 原生 GLVND EGL、Mesa GBM 后端与 Flatpak GL 扩展
- **音频路由配置（仅原厂 5.10 需要）**：[charlotte-linux/kirin9000c-linux-audio](https://github.com/charlotte-linux/kirin9000c-linux-audio) — 原厂 5.10 内核的 PipeWire / PulseAudio 音频配置文件（6.18 已使用标准 ALSA 方案，无需安装）

## 移植到其他麒麟 9000C 设备

内核镜像（`6.18.68-kirin9000c-lts`）与大部分驱动按 SoC 通用化编写，板级差异（PCIe 槽位与供电 GPIO、声卡 Codec、显示桥接 `hisilicon,edid-bridge` 等）均通过设备树描述。适配其他麒麟 9000C 设备（台式机、笔记本、开发板等）时，可参考补丁 `0016` 中的 `arch/arm64/boot/dts/hisilicon/charlotte-w515x.dts` 新增对应的 `.dts` 并按需补充板级外设驱动。

## 致谢

- 补丁 `0002`、`0010`–`0013`、`0016` 中的早期基础启动代码（QHW-100 DTS、UART V500、HUFS UFS、PCIe 框架、CPUFreq、DWC3）参考并基于 [GXDE-OS/linux-mainline-hisi-9000c](https://github.com/GXDE-OS/linux-mainline-hisi-9000c)（`meixu0` / `cha2333` 等贡献者），已在对应补丁头（`Based-on`）与源码文件头明确标注来源与版权声明。
- 平台寄存器与驱动接口参考了社区公开的华为 GPL 内核源码（`kernel_huawei_hepburn`、`android_kernel_huawei_allen`）以及 [liuwang97/linux-l410](https://github.com/liuwang97/linux-l410) 的无串口调试思路。

## 许可证

[GPL-2.0-only](LICENSE)
