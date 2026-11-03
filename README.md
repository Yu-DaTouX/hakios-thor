# HakiOS on Xiaomi 12S Ultra (thor)

在小米 12S Ultra 上用 [HakiOS](https://github.com/oosexgang/hakios-xnu-kernel)（开源 XNU 内核的骁龙移植）启动真正的
iOS 16.5 用户态：从 `launchd` 到 SpringBoard 主屏幕，跑在手机自己的屏幕上，触摸可用。全程在内存中运行（`fastboot boot`），
不刷写任何分区。

*Xiaomi 12S Ultra boots the real iOS 16.5 userland (SpringBoard home screen, touch) on HakiOS, RAM-only. Help wanted: GPU and Wi-Fi.*

内核与 loader 的改动以补丁形式放在 [kernel/](kernel/)（基于上游 HakiOS 内核仓库）。
**正在招募志愿者**：GPU（Adreno 730）和 Wi‑Fi（QCA6490）是最大的两块空缺，见 [docs/open-tasks.md](docs/open-tasks.md)。

## 我们做了什么

- 基于 Project Silicium 的 `pong`（同为 SM8475）做出 thor 的 UEFI，内存启动 HakiOS 的 `xnuloader`，经 USB 传入系统镜像和内核。
- 修好 USB：首次 DMA 时 apps SMMU 有两条 SMR 同时匹配 USB 的流 ID 0，冲突导致整机停住；内核返回后再重启 USB 控制器。
- XNU 进入 iOS 16.5 用户态：`launchd` → SpringBoard 主屏幕；内核跑在 X2 大核上，loader 在 0 号核持续提供 USB（看日志、截图、停止）。
- 新写触摸驱动：ST FTM5，SPI 轮询，多点触控，坐标为 16 位小端。
- 修好卡顿：命令模式面板被 bootloader 设成每秒约刷新 1 次，改为 60 Hz；渲染降为 2 倍像素后滑动帧间隔中位数 16.6 ms。
- 调频（EPSS）和内存带宽投票按 thor 的地址参数化。

细节见 [docs/](docs/)（[USB](docs/notes/usb-smmu-conflict.md)、[刷新率](docs/display-refresh.md)、[触摸](docs/notes/thor-fts-touch-spec.md)、[厂商驱动补丁](docs/notes/thor-vendor-patches.md)）。

## 快速启动

需要：已解锁 bootloader 的小米 12S Ultra、Linux 构建环境（本项目用 WSL2 Ubuntu 24.04）、fastboot/adb。厂商固件和 Apple
文件不在仓库里，请从你自己的手机和固件中提取。

1. **内核**：克隆上游 HakiOS 内核仓库，按 [kernel/README.md](kernel/README.md) 打上补丁，把本仓库克隆到 `devices/thor`，`make thor_defconfig && make kernel`。
2. **UEFI**：Mu-Silicium 检出 `uefi/patches/BASE.txt` 中的提交，打上补丁、覆盖 `uefi/`；用 `tools/gen_thor_binaries.py`
   从你手机的 `uefi_a.img` 生成 `Binaries/thor`，用 `tools/patch_thor_vendor.py` 打四个驱动补丁，放入你手机的 DTB，`tools/build-uefi.sh` 构建。
3. **Loader**：`tools/xnuloader/build-thor-uefi.sh` 编译，`tools/pack-usb.sh` 打包成 `xnu-thor-usb.img`。
4. **系统镜像**：按 HakiOS 的流程，用你自己的 iPhone10,3 iOS 16.5 IPSW 生成 `system.apfs`。
5. **运行**：

```sh
export SERIAL=<adb 序列号>
tools/xl-thor.sh enter xnu-thor-usb.img      # 进入内存中的 loader
tools/xl-thor.sh ramdisk system.apfs         # 上传系统镜像（2.36 GB，约 95 秒）
XL_CMDLINE="rd=md0 bootcpu=7 cpus=4 cpufreq=1 soc_epss=0x17d91000 soc_rsc=0x17a20000 fbscale=2 fts_touch=1 thor_dpu=1 thor_dpu_delay=2 thor_dpu_ar=1" \
  tools/xl-thor.sh run 600                   # 约 30 秒后出现主屏幕
tools/xl-thor.sh reboot                      # 回到 Android（loader 里手机不充电）
```

注意：只用内存启动，不要刷写；thor 上不要传 `touchscreen=1`（那是 POCO X5 Pro 的触摸驱动）。脚本里还有原作者机器的路径，需自行修改。

## 设备详情

| 项目 | 内容 |
|---|---|
| 设备 | 小米 12S Ultra（thor，2203121C） |
| SoC | 骁龙 8+ Gen 1（SM8475）：1×X2 + 3×A710 + 4×A510 |
| 屏幕 | 1440×3200 命令模式 DSC 面板（`mdss_dsi_l1_38_0c_0a_dsc_cmd`），iOS 画面 1125×2436 或 750×1624（`fbscale=2`）缩放上屏 |
| 触摸 | ST FTM5，SPI（QUP wrap0 SE4，GPIO16–21） |
| GPU | Adreno 730（gen7） |
| Wi‑Fi | QCA6490，PCIe 0 + MHI |

| 功能 | 状态 |
|---|---|
| 启动到 iOS 主屏幕 | ✅ |
| 显示（60 Hz） | ✅ 需 `thor_dpu=1 thor_dpu_ar=1` |
| 触摸 / 多点触控 | ✅ `fts_touch=1` |
| 多核 / 调频 | ✅ `cpus=4`、`cpus=7` 均可启动 |
| USB（loader 通信） | ✅ |
| GPU 加速 | ❌ 目前 CPU 软件渲染，仍有轻微卡顿 |
| Wi‑Fi | ❌ 尚无 PCIe 支持 |
| 存储（UFS） | ❌ 系统跑在内存盘里，不保存 |
| 按键、电池/充电、音频、相机、基带、蓝牙、温控 | ❌ 未移植 |

---

致谢 [HakiOS](https://github.com/oosexgang/hakios-xnu-kernel)、[Project Silicium](https://github.com/Project-Silicium/Mu-Silicium)。
许可证：MIT（`uefi/` 沿用 Mu-Silicium 的 BSD-2-Clause-Patent），见 [LICENSE](LICENSE)。Apple 软件和手机固件不在本仓库中。
