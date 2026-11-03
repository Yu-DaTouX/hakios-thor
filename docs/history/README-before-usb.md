# Device: thor based on Qualcomm Technologies, Inc SM8475 (thor)

> **暂停交接（2026-11-03）**：用户已表示重启，并要求先不继续推进。本次没有检查手机连接、构建或启动镜像；下文设备离线描述属于上一轮历史，不代表此刻状态。交接报告：`E:/IOS/handoff/2026-11-03/交接报告.md`；进度表：`E:/IOS/handoff/2026-11-03/进度表.csv`。等待用户新的明确恢复指令。

> **最小开源XNU启动链已在真机连续运行约57秒：RAM根→EL0 PID1→25次计时唤醒（两个标记）→正常返回。不是苹果iOS界面。** 当前 `xnu-userspace-v3` 只在内核上报日志中按顺序找到“标记→存活→定时返回”且无panic时才自动回Android；没有刷写或挂载手机分区。显示：**已点亮**。`boot_args.Video` 指向 bootloader 的 splash framebuffer（0xB8000000，1440x3200），内核文字控制台画出的白字已在真机屏幕可见（2026-11-02 现场照片）。文字尚未铺满屏、局部有重叠字符，几何待调。触摸/存储未适配。完整进度见 [BRINGUP.md](BRINGUP.md)。

2026-11-03 接手复核：16 MiB FD 布局的 loader 仍使用旧栈边界，会在跳入 XNU 前拒绝新栈。已修复为 `0xAB800000..0xAB840000` 并补布局回归测试；新镜像 `build-artifacts/thor-stackfix-v1/` 已真机通过，139.047 秒恢复 ADB、154.047 秒完成 Android 启动，恢复了带 20/90 秒标记及 110 秒定时返回验收的开源用户态基线；槽位仍 `_a`，未写分区。此前两次存储实验的“未返回”不能用于判定 DXE 卡死或 UFS 断电。iOS 16.5 系统卷已在电脑上构建，未启动 iOS 界面。

最新存储诊断：已修复BSD检查点漏收printf消息缓存，`thor-ufsmap-v3`和五寄存器`thor-ufsprobe-v3`均自动回Android。90秒显示版照片确认 HCE=1、HCS=0x10f、RSR=1、两个doorbell为0：控制器启用且空闲，但尚未读盘。DT确认UFS使用SMMU流0xe0；最新只读`thor-ufssmmu-v1`已自动回Android；用户要求补拍后，以同镜像独立profile `thor-ufssmmu-v1b`重跑一次，135.047秒再次自动回Android，路由照片已取得，具体上下文见下段。未改SMMU配置、未写分区；iOS界面仍未启动。照片、哈希与一次性profile详见BRINGUP。

最新上下文补拍已取得：用户明确授权后，`thor-ufsctx-v1b`以同镜像仅重跑一次，135.204秒自动回Android，图2清楚显示CBAR=0x1f000、SCTLR=0x0a9f00e0、TCR=0、TCR2=0x60、TTBR0/1=0。虽路由到translate上下文0，但M=0且stage2 bypass；通用SMMUv2规范支持此时不做页表地址重映射，暂不需要遍历零页表根。不把这升级为全SoC的PA=IOVA或读盘证明：旧描述符、新DMA及控制器接管仍待验证。该段为mode5历史阶段，后续无人值守进展见下段；证据与约束见BRINGUP。

**最新无人值守状态**：mode6受限旧UTRD首32字节CPU只读快照以专属marker验收，`thor-utrd32-v1`在45.438秒自动回Android；这不证明读盘或描述符可重放。mode7追加旧UPIU的READ10/16编码检查，`thor-oldread-v1`150秒未回Android，随后ADB/Fastboot均无设备；已停止测试、未重跑，需人工恢复Android但不需拍照。失败位置未知，不能断言校验拒绝或读取fault。当前源码/LocalPayload为mode7，92项实际代码离线场景通过；无磁盘命令、SMMU/分区写入，真实iOS用户态仍未运行。2.48GB系统卷xz后仍2.36GB，现有RAM通道不容纳；详细结果、固定哈希与下一步安全约束见BRINGUP。

**上一轮技术快照（2026-11-03；非当前设备状态）**：用户恢复mode9后，新增独立一次性mode10 `thor-hcecycle-v1`，HCE重新启用/就绪/最终停止、完全不发UIC，45.265秒回Android；mode11 `thor-phycheck-v1`在100ms稳定等待后只发一次DME_GET，要求lane0 TX FSM为HIBERN8=1并最终停止，45.593秒回Android。结论来自固定镜像成功分支，未导出原始日志，不代表读盘。随后mode12 `thor-linkphy-v1`先验证PHY，再只发一次LINK_STARTUP并最多等5000ms，150秒未返回，ADB/Fastboot均无设备；已停止、未重跑，实际失败阶段未知，不能断言链路或PHY故障。当前源码/LocalPayload是mode12，180项实际BSD模型、17项日志、22项恢复及调用者、4项布局等回归通过。没有安装DMA队列、响doorbell、发磁盘请求或写分区，native UFS仍关闭；真实iOS用户态未启动。当时USB不可见后已停止；现用户表示已重启并要求暂停，本次未复核连接，不自动要求恢复或启动测试。固定哈希、参考平台hook限制与证据见BRINGUP。

只在电脑端检查：`python hakios-thor/devices/thor/check.py`（从 `E:/IOS` 运行）。

Made by `tools/new-device.py` on 2026-11-02, from the file device-tree.dtb. Edit it as the port goes.

| What | Value |
|---|---|
| Board (the tree's `model`) | thor based on Qualcomm Technologies, Inc SM8475 |
| Compatible | `qcom,cape-mtp qcom,cape qcom,mtp` |

## The SoC addresses

No reference tree to compare with (devices/redwood/prebuilt/device-tree.dtb is missing).

| Argument | Value | Against the reference |
|---|---|---|
| `soc_ipa_base` | `0x3e40000` |  |
| `soc_gsi_base` | `0x3e04000` |  |
| `soc_ipcc` | `0xed18000` |  |
| `soc_aoss` | `0xc300000` |  |
| `soc_rsc` | `0x17a20000` |  |
| `soc_apps_smmu` | `0x15000000` |  |
| `soc_cmd_db` | `(not found)` | **missing**: the tree has no node this was read from; see the table in devices/redwood/README.md |
| `soc_mpss_mem` | `(not found)` | **missing**: the tree has no node this was read from; see the table in devices/redwood/README.md |
| `modem_ipa_fw_at` | `(not found)` | **missing**: the tree has no node this was read from; see the table in devices/redwood/README.md |
| `soc_smem` | `0x80900000` |  |
| `soc_imem` | `0x14600000` |  |
| `soc_ipa_stream` | `0x5c0` |  |
| `soc_ipa_stream_uc` | `0x5c2` |  |
| `soc_pas_mpss` | `(not found)` | **missing**: the tree has no node this was read from; see the table in devices/redwood/README.md |
| `soc_pas_ipa` | `0xf` |  |
| `soc_ipa_fw` | `ipa_fws` |  |

`soc.args` contains the 12 parameters the upstream extractor recognized. Four are still missing; none has been hardware-tested for this port. No `pull-soc.sh` was generated in this checkout. Do not use these values as proof that the reference drivers work on SM8475.

## What is this phone's own

The kernel, loader and user space know nothing about a phone: addresses, interrupts, rails and firmware
come from its tree and its Android. What is written for one phone is the list below. The head of each file
says where its numbers came from; that is the map of what to rewrite.

- [ ] **UEFI**: the firmware that starts the loader: devices/redwood/uefi/ is a port of Mu-Silicium; the vendor's drivers are extracted from your own phone (uefi/README.md)
- [ ] **Display, buttons, touch**: drivers/input/hakios.input.c, hakios.buttons.c, hakios.goodix.c (the reference phone's controller; another phone has another)
- [ ] **Storage**: hakios.ufs.c and hakios.ufshc.c (UFS); a phone with eMMC needs another driver
- [ ] **CPU clocks**: hakios.cpufreq.c
- [ ] **GPU**: hakios.adreno.c (Adreno 642L here: another generation needs its own firmware and registers)
- [ ] **Wi-Fi**: hakios.wifi.c, hakios.lx.c and wifi/lx/ (the WCN6750 radio of the reference phone)
- [ ] **Audio and battery**: hakios.adsp.c, hakios.audio.c, hakios.sound.c, hakios.speaker.c, hakios.mic.c, hakios.battery.c
- [ ] **Cellular**: hakios.mpss.c, hakios.qmi.c, hakios.nas.c, hakios.ipa.c, hakios.cell.c; soc.args carries the addresses, the IPA layout is for IPA 4.11 (docs/cellular.md)
- [ ] **Haptics and cameras**: hakios.haptic.c, hakios.camera.c

## Configuration

The kernel's settings are layered the way an Android kernel's are: the common kernel, the SoC's, this phone's
(`docs/configs.md`). Two short files make this phone a configuration:

    devices/thor/configs/thor.config          CONFIG_DEVICE="thor"
    devices/thor/configs/thor_defconfig        #include common_defconfig
                                              #include sm8475.config
                                              #include thor.config
    devices/thor/soc/configs/sm8475.config    CONFIG_SOC="sm8475"

Then `make thor_defconfig`. Turn on only what this phone has been shown to do; `tools/hakios-config.py check` says what the
choice needs.

The drivers are part of the configuration too (`docs/drivers-config.md`): every one is built unless a configuration leaves it out,
and the addresses, pins and rails in each are the reference phone's. Leave out in `configs/thor.config` what has not been
ported to this phone yet (`# CONFIG_HAKIOS_GOODIX is not set`, ...; `configs/qemu_defconfig` leaves out all of them), and put
each one back when it has been made to work here. `tools/hakios-config.py show` lists what is built in.

## Firmware

初始配置不启用厂商固件。本机 XBL 与独立 UEFI 分区副本保存在仓库外的 `E:/IOS/thor-preflight/`；真正的固件卷来自 `uefi_a.img`，已按分节提取并校验。通用 loader 仍不用于 thor；独立 thor loader 与受限 XNU 单核检查点已通过。当前诊断包含内核但无苹果用户空间，不是可刷系统，不能运行 redwood 固件或通用手机启动脚本。构建产物、启动阶段地址复用和后续阻塞详见 [BRINGUP.md](BRINGUP.md)。

## Before you open a pull request

`tools/provenance-check.py` must pass: no vendor firmware, no UEFI drivers, no Apple files in the tree.

## The repository

A HakiOS device repository: what is true of this device and of no other. The kernel, the loader, the drivers and the tools are
the common repository's; the sm8475 family's facts are in `soc/`, carried with the device. How the three are put together:
[docs/porting/repositories.md](https://github.com/oosexgang/hakios-xnu-kernel/blob/main/docs/porting/repositories.md).

| File | What |
|---|---|
| `device.conf` | what the device is, and how far each part of it works: its page in the documentation is made from it |
| `configs/thor_defconfig` | the common kernel, the SoC's fragment, this device's: `make thor_defconfig` |
| `configs/thor.config` | what is this device's own: the drivers built in, the arguments it needs |
| `soc/` | its SoC family's layer (sm8475): `soc.conf`, `configs/sm8475.config`, the SoC's drivers; carried here so that this one repository is all the device needs |
| `drivers/` | drivers of its own, if it needs any (`drivers/<subsystem>/conf`, as in the common repository) |

Every phone driver of the common repository is left out to begin with: their addresses and pins are the phone they were written
for. Put one back in `configs/thor.config` when it has been made to work here, and say so in `device.conf`.

Check with `tools/hakios-device.py check thor`.
