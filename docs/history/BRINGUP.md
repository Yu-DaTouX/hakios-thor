# thor 移植进度：RAM 根与首个 EL0 用户进程已短时启动（不是 iOS 界面）

日期：2026-11-02 起；最新续接为 2026-11-03。

**暂停交接（优先本段）**：用户最新表示“我已重启”，并明确要求先不继续推进，只编写交接报告和进度表。本次未复核ADB、Android、槽位或温度，不沿用上一轮USB不可见为当前状态，也不自动启动新测试。报告：`E:/IOS/handoff/2026-11-03/交接报告.md`；配套：`E:/IOS/handoff/2026-11-03/进度表.csv`。真实Apple用户态尚未启动；需用户新的明确指令才恢复推进。

用户已授权测试及刷写这台小米 12S Ultra，并表示没有需要备份的个人数据。授权并不能让其他机型镜像兼容；当前没有对手机执行 flash、erase、解锁、切换槽位或分区表修改。

## 已完成

- 克隆参考仓库 `MrMoxing/ios-alioth`，固定检查提交 `9870135bc32de51f64e2fc62f498b2afb654357a`，路径 `E:/IOS/ios-alioth`；未运行其中的启动脚本。
- 建立独立主线工作树 `E:/IOS/hakios-thor`，基础提交 `96ffbc532e970f3540885755d457e401e04d4707`。现已取消稀疏检出。Windows 主源码在该路径，Linux 原生构建副本位于 `/home/thorbuild/hakios-thor`。
- 实机短暂进入 Fastboot，返回 `product: thor`、`unlocked: yes`、`Device unlocked: true`、`Device critical unlocked: true`。
- Fastboot 返回 Android；随后 `sys.boot_completed=1`，ADB 仍可用。这解除了首次预检中 Android 伪装属性造成的解锁疑问。
- 从本机 DTB 生成 `devices/thor/`、SM8475 SoC 层及初始配置。生成器只提取到 16 项 SoC 参数中的 12 项，不能认为蜂窝或其他驱动已完成适配。
- 初始配置禁用全部 25 个可选驱动，包括参考机型的 GPU、触摸、时钟、热管理、UFS 和 QEMU virtio 驱动；`CONFIG_FIRMWARE="none"`，唯一启动参数为 `cpus=1`。这只是配置检查，不是运行安全保证。
- 只读提取本机 XBL 及独立 `uefi_a` 分区。确认 XBL 没有 UEFIReader 可识别的固件卷；从 `uefi_a` 副本解析出 152 个模块、377 个带数据分节，逐文件回读与 SHA-256 校验通过。固件保留在工作树外，未执行提取出的代码；详见 `E:/IOS/thor-preflight/UEFI-提取说明.md`。
- 使用本机已有 MSVC 编译器完成真实 C 函数的离线测试；在 Ubuntu 的 GCC 下也已通过。新增 GICR 范围/步长传递与校验，未知显示平台不再无条件进入 QEMU MMIO 回退；这些不是 thor 整机移植完成。
- 用户手动重启电脑后，已安装并验证 WSL 3.0.3、Ubuntu 24.04 LTS / WSL2、Clang/LLD 18 和构建依赖。编译使用密码锁定的非特权用户 `thorbuild`；没有自动重启电脑。
- 已从当前源码完整编译 placeholder ARM64 EFI loader 和当前 thor 配置的 XNU。完整编译发现并修复了 GIC 的头文件冲突；收尾依赖补齐 `libncurses-dev`、`python-is-python3`。没有放宽构建失败判据，详情及产物在下文。
- 已获取 Mu-Silicium 的稀疏参考源码，提交 `6b3d90b79e191e08171bfedd3980234a7e49d340`，路径 `/home/thorbuild/Mu-Silicium`。后续已获取构建所需的 Mu 子模块和隔离 Python 环境，并完成最小 thor UEFI 的源码构建。补上官方四补丁及 PCD 优先派发后，正反信号验证 13 项架构协议齐全，无 DXE 检查点的 BDS 12 秒定时事件版自动返回 Android；仍不是整机驱动或 XNU 移植完成。

## 手机和引导约束

| 项目 | 实测 |
| --- | --- |
| 设备 | Xiaomi 12S Ultra / 2203121C / thor |
| SoC / GPU | SM8475 / CAPE / Adreno730v3 |
| 运行系统 | Android 16，OS3.0.318.0.WPCCNXM |
| 当前槽位 | a |
| Fastboot 模式 | is-userspace: no，即 bootloader Fastboot |
| max-download-size | 805306368 字节，768 MiB；不能直接向原厂 Fastboot 传 2.5 GB 单文件 |
| boot_a 分区 | 201326592 字节，192 MiB |
| vendor_boot_a 分区 | 100663296 字节，96 MiB |
| DTB 根 compatible | qcom,cape-mtp / qcom,cape / qcom,mtp |
| CPU MPIDR | 0x000、0x100、0x200、0x300、0x400、0x500、0x600、0x700 |
| GICD | 0x17100000，长度 0x10000 |
| GICR | 0x17180000，长度 0x200000 |
| redistributor-stride | 0x40000 |
| splash 保留区域 | 0xb8000000 + 0x2b00000；尚未验证 GOP 的实际 framebuffer、行跨度或像素格式 |

### 已确认不能照搬的地址和实现

1. `ios-alioth` 的 GICD/GICR 是 `0x17a00000 / 0x17a60000`，其步长/范围原固定为 `0x20000 / 0x100000`。本地主线补丁现已把范围和 64 位步长从 loader 平台描述写入 Apple DT，内核读取后按动态步长扫描；缺失该属性时保持旧 `0x20000` 缺省。新增物理地址加法、末端溢出和 64 KiB 对齐检查，使用 memcpy 读取可能仅 4 字节对齐的属性。已通过 host C 测试及完整 ARM64 内核构建；后续专用 thor loader 已注册本机参数，并在 checkpoint 21 及后续真机实验中经过 GIC 初始化。尚未独立验证持续计时中断或多核。
2. K40 的 UEFI FD 地址 `0x9fc00000` 落在本机 DTB 的 `camera_region`（`0x9f500000..0x9fd00000`）内，且其 3 MiB FD 跨到后面的 ADSP 保留区；不能照搬。
3. 参考与主线载荷默认地址 `0xf0000000` 不在本机 DTB `/memory` 列出的任一 RAM 范围中；不得作为已验证可用内存使用。
4. Mu-Silicium 的另一台 SM8475 设备 `pong` 使用 `0xa7100000` 放置 FD，但该地址落在本机 `ramoops`（`0xa7000000..0xa7400000`）中。共享 SoC 并不证明能共享整机内存图。
5. Mu-Silicium `PalimaPkg` 明确包含 SM8475 平台，GIC 基址与本机一致，可作为芯片级参考。尚未找到可直接复现的 thor 整机引导包；这是本轮检索结果，不是对所有私有或第三方分支的穷尽结论。

未知 GOP 直接进入 QEMU `ramfb_phone_screen()` 的回退现已在本地源码中移除：先通过固件提供的 FDT 根兼容串或 ACPI RSDP 信息识别 QEMU，其余不匹配已知显示平台的情况返回 EFI_UNSUPPORTED；此选择发生在读取固定 PAYLOAD_BASE、异常钩子和 watchdog 初始化之前。FDT 检查版本、块边界与重叠、属性 padding、结构闭合和 END；ACPI2 检查长度与扩展 checksum。

识别仍依赖可信的 UEFI 配置表指针和固件标记，不是硬件认证：redwood 的原有固定 GOP 地址启发式仍保留；BOCHS OEM ID 也不是对任意 QEMU 机器布局的证明。FDT v16 及更早版本不在新识别器支持范围内。打包器仍固定 redwood 路径和地址，Makefile 默认设备也是 redwood，运行器还会附加参数；这些没有被伪装成可用 thor 启动方案，禁止直接运行。

上述内存判断最初来自标准库解析本机 DTB 后的区间比较。本轮另用 Ubuntu `fdtget` / libfdt 独立解码，确认全部 `/memory/reg` 范围，以及 camera、ADSP、ramoops、splash 四处保留区的地址与长度；未对物理地址进行读写，也未执行其他机型镜像。

### 本机 UEFI 的启动阶段证据

本机 `uefi_a.img` 的 ELF 容器入口和唯一 PT_LOAD 段地址均为 `0xA7000000`，段的文件大小/内存大小为 `0x2A0000`。其提取出的 `uefiplat.cfg` 也声明 `UEFI FD = 0xA7000000 + 0x400000`、`UEFI Stack = 0xA760D000 + 0x40000`。ELF 容器的 e_machine 是 40，不能用这个封装字段替代内部执行模块的架构检查；95 个 PE32 分节另行核对，全部为 AARCH64（0xAA64）。

这说明原生固件的 FD 与 Android 的 ramoops 存在跨启动阶段复用。因此，pong 地址与 ramoops 重叠不是“该地址在任何阶段都不能用”的证明，但也不能据此把 pong 布局当作已验证的 thor 布局。不能直接使用这个重叠布局。本轮实际诊断版另选原生 Kernel 窗口内的地址，避开旧固件 FD、栈和堆；详见后续记录。

`uefiplat.cfg` 是固件内的静态输入，不等于启动时 EFI GetMemoryMap 的实测结果：它指定的 `uefiplatLA.cfg` 不在当前提取清单中，且其 PIL Reserved 与 Display Demura 区间重叠。不能直接把整份静态表转换成 thor 的 MemoryMapLib，也不能据此认定固件运行时一定发生冲突。

## 本地固件资料

原始资料保留在 `E:/IOS/thor-preflight/`，未上传或公开：

| 文件 | 字节数 | SHA-256 |
| --- | --- | --- |
| device-tree.dtb | 911204 | ccc7e280cf6de59992893d435dbe312bf7efd7dac6781616f9db979096883a11 |
| xbl_a.img | 8388608 | 405f46498b27eace6bea3d17b2fb934ba36c1d2ecfdd31749cfc3e82080ed38e |
| uefi_a.img | 5242880 | b79fcd3bbeb6c3e761af314d177a6d416cede52155ae6fd17ceca3138f112bff |

XBL 已检查 ELF magic 与完整分区长度。没有备份或修改用户数据分区，没有导出设备凭据；固件模块仍属于厂商，不提交到公开仓库。

## 现在可执行的检查

在 `E:/IOS` 使用 Windows Python，不会操作手机：

```bash
python hakios-thor/tools/loader-platform-test.py
python hakios-thor/devices/thor/check.py
python hakios-thor/tools/hakios-device.py check thor
python hakios-thor/tools/hakios-config.py defconfig thor
python hakios-thor/tools/hakios-config.py show
```

以上检查已通过；这些配置检查本身只能证明一致性，手机可启动仍未验证。检查脚本同时核对 defconfig 与存在时的实际 `.config`，使用显式失败退出，`python -O` 下也保留校验；4 项负向检查分别验证拒绝错误设备、启用厂商固件、多核参数和启用 GPU 驱动。

上游 `soc-args-test-aoss.py` 的 6 项测试通过。`hakios-device-test.py` 原样在 Windows 上因临时 Git 作者身份缺失及只读 Git 对象清理失败而中断；仅在测试进程内设置虚拟身份，并将只读清理兼容处理限制在系统 TEMP 后重跑，17 项测试全部通过，没有修改全局 Git 配置或上游测试源码。本轮另有 201 项 host C 检查通过，使用现成 MSVC、C11 和 /W4 /WX：提取生产 select_platform、DT writer、GIC 校验和扫描函数，测试真实 Apple DT 字节缓冲往返（读取端是测试属性访问器，不是完整 SecureDT 或 MMIO 映射）。覆盖 malformed FDT/ACPI、空/错误 GOP、多配置表、旧/新步长、八核扫描、步长空洞和越界拒绝，并验证本机 DTB 不会被识别为 QEMU。同样的 201 项检查在 Linux GCC 下也已通过，Linux 上的 17 项设备配置回归也通过。完整 ARM64 构建另见下文；完整配置测试套件和 QEMU 启动尚未进行；后续已另外打包 thor UEFI 诊断镜像，并做了一次未完成的真机临时启动，详见后文。

现阶段不要运行 `make phone`、`xl enter`、`mkxnuimg.py` 或参考仓库的 `boot-one.*`：thor 引导尚未适配，这些路径仍可能使用参考机的默认固件、地址或设备选择。也不要把 `.config` 的检查成功理解成完整启动链已受到保护。

## 本轮 Linux 源码构建

XNU 源码固定为 `xnu-8796.121.2`（`c54f35ca767986246321eb901baf8f5ff7923f6a`），HFS 为 `hfs-627.100.6`。SDK 使用 Theos `iPhoneOS16.5.sdk`，SDK 仓库提交 `0222fd5413cf4b9af096f37b4621afa2688572f7`。

在 Linux 构建副本目录执行：

```bash
python3 tools/hakios-config.py defconfig thor
python3 devices/thor/check.py
JOBS=8 bash tools/make-kernel.sh -j8
```

构建入口返回 0；底层 make 仍返回 2，但失败目标只剩上游已声明的 `check_all_exports` / `.symbolset` 及其父目标。没有修改 `tools/make-kernel.sh` 的判据。LLDB 调试文件的原始失败来自缺少 `python` 命令；补齐标准包后重新触发安装，并额外独立检查 150 个已安装 Python 文件，全部通过。原脚本的一些无效转义序列仍有 SyntaxWarning，不是零警告构建。

| 本地研究产物 | 字节数 | SHA-256 |
| --- | ---: | --- |
| `E:/IOS/build-artifacts/loader-open-arm64.efi` | 68096 | d1f8cf71c65068ad91d3172e362aeafee6b9c4ad8dcd26e1c3bae17f3336da99 |
| `E:/IOS/build-artifacts/hakios-kernel-thor-config.arm64` | 14817600 | b216d52461b7e89481aa26306a7d2e6b03c29c81531fcce8bfb0d2e763215e53 |

loader 已验证为 AARCH64 EFI application，使用占位身份；内核已用 `file`、`otool -hv` 及独立二进制头解析验证为 Mach-O 64-bit ARM64 EXECUTE。原始链接结果、Linux 根目录副本与 Windows 导出文件内容一致；修改后的 GIC 对象时间早于链接产物。这两个 XNU/loader 产物均不是 Android boot image，未在手机上启动，也不是完整 iOS。后续真机测试使用的是另外构建的 UEFI 诊断镜像，不含这两个文件。

日志：`E:/IOS/wsl-setup/kernel-build-final.log`、`kernel-lldb-verified.log`、`loader-build.log`。完整安装和续接步骤见 `E:/IOS/wsl-setup/安装状态.md`。修改 Windows 主源码后须先同步到 Linux；尤其 GIC 文件还要同步到已展开的 `xnu-src/xnu-8796.121.2/osfmk/arm64/`，现有构建脚本不会自动同步它。

## 首次 thor UEFI 诊断构建与真机临时启动

日期：2026-11-02。源码覆盖层保存于 `E:/IOS/thor-uefi/`，同步至 Linux Mu-Silicium 工作树；厂商固件仍在仓库外。新增内容不是 `hakios-kernel` 的替代内核，也不含苹果用户空间。

### 实际完成

- 建立 `Platforms/Xiaomi/thorPkg` 的 DSC/FDF、MemoryMapLib、ConfigurationMapLib 和诊断 BDS。只构建 RELEASE，拒绝 DEBUG 直接清理未验证 framebuffer 的路径。最终 FV 包含 17 个源码模块，独立提取后确认 1 个 AARCH64 TE、16 个 AARCH64 PE；没有厂商驱动、显示、USB、存储、普通启动管理器或 XNU。
- 构建保留 `ENABLE_SECUREBOOT=1` 和内存保护。变量服务按上游 `PcdEmuVariableNvModeEnable=1` 在 RAM 中模拟，不访问手机持久 NVRAM。补齐 Capsule Arch 模块；诊断 BDS 的 DEPEX 明确依赖另外 12 个必需 Arch 协议，避免 RELEASE 断言被消除后误认为所有服务已就绪。
- 单核，Null PlatformSec/PlatformPei，不做 Palima 默认的 MDP SMMU detach 或唤醒其他核心。仅映射本机 GICD/GICR MMIO；诊断 BDS 设计为进入后等待 12 秒，再尝试 PSCI SYSTEM_RESET。若 SEC/DXE 停住，或 SMC 返回，该流程不保证自动恢复。
- 为避免覆盖原生 UEFI 区，诊断 FD 放在 `0xA9000000 + 0x300000`，栈为 `0xA9400000 + 0x40000`，堆为 `0xAA000000 + 0x4000000`。三者在本机静态 cfg 的 Kernel 窗口 `[0xA8000000,0xB8000000)` 内，并通过 libfdt 检查 RAM 覆盖和全部带固定 reg 的 reserved-memory 冲突。这个静态检查不等于硬件运行时所有权认证。
- 从本机只读核对 boot/vendor_boot 头：均为 v4；原内核是 raw ARM64，text_offset=0、flags=0xA。诊断同样使用 raw ARM64/v4，不追加他机 DTB，RAM disk 是只含 TRAILER 的空 cpio.gz；v4 的 4096 字节 GKI 签名区按上游打包器生成零占位，**不是已签名或 AVB 认证的镜像**。
- 独立检查本机 ABL 解压后的 PE：存在 GetMemoryMap（Boot Services 偏移 0x38）→ExitBootServices（0xE8）的调用与重试序列，调用成功分支后再进入内核间接跳转。片段在 `E:/IOS/wsl-setup/thor-abl-handoff-disassembly.log`；这是静态证据，不是现场执行轨迹。
- 新 BootShim 在 EL1/EL2 的 M/C 关闭前提下，拒绝目标区与正在执行的 shim/源 FD 部分重叠，允许原地免拷，复制后执行屏障和指令缓存失效，再跳至 FD。必须先链接以解析 ADR 重定位，不能把未链接 `.o` 直接 objcopy 当作正确引导段。已对最终链接机器码执行 14 项 Unicorn 测试：正常搬运、逐字节比较、原地、边界相接、两侧重叠和模拟的 EL/SCTLR 拒绝；缓存、DAIF、CurrentEL/SCTLR 与 PSCI 在模型中被拦截，**不构成真实硬件验证**。EL0 不在真实入口支持范围内。
- 从完整本机分节生成了 `E:/IOS/thor-preflight/uefi-inf-catalogue/`：91 个驱动 INF，保留原始 PE/DEPEX；IPCC/GLink 的 2 个逐字节相同重复项只做目录记录，不覆盖。独立逐字节比较通过；3 组包装边界测试通过。这些驱动未进入本次 FV，尚未选择可用整机驱动组合。

### 真机结果：失败后已恢复

受控入口 `E:/IOS/thor-uefi/tools/boot_diag_once.py` 默认只读预检，显式 `--run` 才做一次测试；固定设备序号和诊断镜像 SHA-256，在 Fastboot 再确认 `product: thor`、`unlocked: yes`、下载大小及原槽位。已有测试日志时拒绝重复运行。没有 flash、erase、解锁或槽位切换命令。

本轮手机电量 100%、温度 30.6°C，Fastboot 确认槽位 a，实际执行：

```text
fastboot -s <serial> boot E:/IOS/build-artifacts/thor-diag-v2/thor-diag-boot-v4.img
Sending 'boot.img' (3088 KB) OKAY
Booting OKAY
```

120 秒内没有返回 Android，后续也未发现 ADB、Fastboot 或 Qualcomm USB 枚举。**不能据此确定是搬运段、SEC、DXE、BDS 还是监控固件停住；更不能记作 UEFI 已成功运行。** 没有自动重试。

用户按指导长按电源退出临时执行后，已重新只读确认：`sys.boot_completed=1`、槽位 `_a`、ADB 在线、电量100%、温度31.7°C；`/sys/fs/pstore` 为空，bootreason 为 `bootloader`，没有可用的阶段日志。没有写入手机分区或重启电脑。

| 研究产物 | 字节数 | SHA-256 |
| --- | ---: | --- |
| `build-artifacts/thor-diag-v2/thor-diag-boot-v4.img` | 3162112 | 751f728a4befa88dcaa9a11554e646c6c72fc69386ca4574b3c64cc63388894b |
| `build-artifacts/thor-diag-v2/thor-diag-uefi.fd` | 3145728 | d1537f524779855140ce8ef0574ececf0943200fcaf4c8c779ac13430c137248 |

日志：`wsl-setup/thor-diag-verified-build.log`、`thor-diag-packaging-verified.log`、`thor-diag-phone-test.json`。较早失败的构建/打包日志保留，Linux `thor-diag-v1` 带 INCOMPLETE，不可当作完成结果。当前 v2 只作为失败实验留档，**不要直接刷入或盲目重试**。

失败后的独立只读复核（`openai-codex/gpt-6.1-sol`）未找到新的必需 Arch 协议漏项、BDS 自身依赖环或五区域内存图的必然失效。优先排查范围是 FV 入口/SEC 建栈/MMU、SEC 解压或装载失败的静默返回、DXE 协议未成功安装，以及计时/复位通道本身；这些是候选，不是已定位根因。14项仿真在跳入FD之前停止，不能排除这些阶段。

下一步先建立能区分搬运/SEC/DXE 的单检查点可观察诊断，再决定新的实验；不能只用“12秒后复位”作为成功判据，也不直接切换到会清理 framebuffer 的 DEBUG。XNU/完整 iOS 仍未进行真机启动。

### 阶段二分结果（2026-11-02，全部为临时 fastboot boot，无分区写入）

每版只改变一个检查点，立即 PSCI 复位，不依赖 USB、显示或计时；每次都由本机固定哈希入口执行，已有日志即拒绝重复。

| 检查点 | 位置 | 真机结果 |
| --- | --- | --- |
| entry-reset-v1 | 镜像第一条指令，寄存器清零后 SMC | 约 29 秒自动回 Android |
| copy-reset-v1 | 完成 3 MiB 受保护搬运后 | 自动回 Android |
| sec-entry-v1 | FV 内 SEC 函数入口 | 自动回 Android |
| sec-memory-v1 | SEC 内存/HOB/MMU 初始化后 | 自动回 Android |
| sec-fv-v1 | FV 解压成功后 | 自动回 Android |
| sec-dxe-v1 | DXE core 的 DxeMain 入口 | 自动回 Android |
| bds-entry-v1 | BDS 被派发时立即复位 | **120 秒未返回，需长按电源** |
| dxe-arch-v2 | 派发完成点：缺失则重启、齐全则关机 | 自动重启回 Android = 至少一个协议缺失 |
| dxe-reach-v1 | 同位置，无条件关机 | **实际关机**（黑屏） = 确实到达该点 |

因此：ABL 入口、受保护搬运、SEC 入口、MMU/栈、FV 解压、DXE core 启动、DXE 派发及 `CoreDispatcher` 之后的位置**均已实测到达**；确认存在至少一个必需架构协议未安装，所以 BDS 的 DEPEX 永远不满足，这也解释了 bds-entry 卡住。

早期 `dxe-arch-v1` / `thor-dxe-arch-v3` 已上机，但忙循环延时不能可靠区分协议状态；该实验只留档，不作为成功证据。后续统一采用关机/重启及反向检查。

### 具体缺口：上游定时器补丁未应用

Mu 的官方 `build_uefi.py` 会在构建前对 `Mu_Basecore` 应用 `Timer` / `Auth-Service` / `Boot-Manager` / `Usb-Bus` 四个补丁；本工程直接调用 `DeviceBuild.py`，**跳过了该步骤**，已在源码确认（`PcdTimerFreqOverwrite` 计数为 0、DSC 未设值）。

`Timer.patch` 的作用是在 `CNTFRQ_EL0` 读作 0 时回退到 `PcdTimerFreqOverwrite`；Qualcomm 平台由 DT 提供频率，这一回退缺失会导致定时器初始化失败、`Timer` 架构协议装不上，正与“到达派发完成点但协议缺失”的实测一致（因果尚未在真机逐一确认）。

已处理：新增 `tools/apply_mu_patches.py`（幂等、可还原、校验四个补丁均已应用），并在 `thor.dsc` 设 `PcdTimerFreqOverwrite|19200000`，取自本机 DT 的 `arm,armv8-timer` `clock-frequency = 0x124f800`（19.2 MHz），不是借用其他机型。

产物 `thor-dxe-arch-v6`（镜像 SHA-256 `4a5264595f04938d4a5c3c00b5bcd2d33faadd16b2a1ef2758b615aaf1785335`）已上机，仍自动重启。随后 Timer 单项检查在缺失时关机，实际 120 秒无 ADB，用户确认纯黑屏并手动开机：支持 Timer 仍缺失。**四补丁与频率配置不是充分修复，不能认定 Timer 曾是唯一根因。**

### 根本阻塞：PcdDxe 自依赖且缺少优先派发

最终构建报告（不只是 INF 源码）显示：`PcdDxe` 继承 `DxePcdLib` 的 `gEfiPcdProtocolGuid` DEPEX，形成自依赖；CPU、GIC、Timer 等也都依赖它。thor FDF 未包含官方平台的 APRIORI，因而不能启动这条协议链。

已在 `thor.fdf` 加入仅含 `PcdDxe` 的 `APRIORI DXE`，没有强制跳过其他驱动的依赖，也没有引入他机二进制。`tools/check_layout.py` 与 3 项 `test_dxe_bootstrap.py` 回归检查限制该表只能包含 PcdDxe；生成的 FV 中确认存在 DXE APRIORI 文件。`tools/build.sh` 现在会幂等应用四个上游补丁，并运行 bootstrap/BDS 测试，避免再次漏步骤。

| profile | 镜像 SHA-256 | 实测结果 |
| --- | --- | --- |
| dxe-arch-v3（旧 v6） | 4a5264595f04938d4a5c3c00b5bcd2d33faadd16b2a1ef2758b615aaf1785335 | 自动回 Android，仍有缺项 |
| dxe-timer-v1 | 39a554c0f161f5043f2c0e7197c98e10ef0769cbd30d18f8450da7c3f6fe15e9 | 缺 Timer 则关机；120 秒无 ADB，用户确认黑屏并开机 |
| dxe-pcd-bootstrap-v1 | f185f02830a1d31fe7350f0f16de12ed122647c20b0277a1a6cc43ed30b829ad | 全齐则关机；用户确认黑屏并开机，单凭这一轮不足以排除卡住 |
| dxe-pcd-confirm-v1 | 9375d8ae2ced769f18b3bc39b93f0064b430d2461697c2b494e494b53b521b6a | 反向信号：全齐才重启；自动回 Android，与上一轮互证 13 项齐全 |
| bds-timer-v1 | eb879de7b9c70afd0b72d07a2d1e15b5802a63d20d2f4577c553121fe0b5a0d3 | 无 DXE 临时检查点；BDS 等待真实 12 秒 timer event 后复位，自动回 Android |

最后一轮 `temporary_boot_command` 在 13.672 秒，ADB 回来在 42.234 秒、Android 启动完成在 55.015 秒，即 boot 被接受后约 41.343 秒启动完成；与上一轮立即复位约 31.328 秒相比，符合额外等待约 12 秒的预期（ADB 轮询/Android 启动有波动，不把耗时当作唯一证据）。BDS 只有 timer API 全成功才重启，任一步 API 返回错误则关机；模拟测试编译真实 BDS C 源码，覆盖成功、Create/Set/Wait/Close 四种失败及协议安装返回值。正反协议检查、已还原的核心源码和 BDS 控制流共同支持本轮最小 UEFI / BDS / 定时器中断路径通过；没有现场串口日志，不能外推为其他硬件工作。

原始 JSON 的 `bds_execution_proven` 是通用 runner 固定写入的保守默认值，不会根据“Booting OKAY”或自动返回自行改成 true；原始记录未回填改写。以上结论来自多轮实验与源码复核。

### 当前源码与续接状态

- 手机：最后只读确认 `sys.boot_completed=1`、`_a` 槽位、ADB 在线，温度 35.2°C；全部为 `fastboot boot`，没有分区写入。
- Linux `Mu_Basecore`：四个上游补丁保留且反向校验通过；DXE 的两个文件已验证无实质残留后还原为 Git 原始字节，SEC/DXE 均不再带临时检查点。
- 本节描述上一阶段的 3 MiB / BDS 定时诊断基线，产物在 `E:/IOS/build-artifacts/thor-bds-timer-v1/`；当前已推进到下面的 8 MiB / thor loader / XNU 检查点版本，不能混用新旧内存布局或输入。
- 实验原始日志：`E:/IOS/wsl-setup/thor-dxe-arch-v3-phone-test.json`、`thor-dxe-timer-phone-test.json`、`thor-dxe-pcd-bootstrap-phone-test.json`、`thor-dxe-pcd-confirm-phone-test.json`、`thor-bds-timer-phone-test.json`；相应 `*-build.log` 保存完整构建过程。
- 最终回归日志 `E:/IOS/wsl-setup/thor-bds-final-regression.log`：完整 RELEASE 重建、3 项 bootstrap 回归、BDS 成功/四种 API 失败/安装返回值模拟、3 项厂商包装测试、subset 自检和 14 项 ARM64 shim 机器码测试均通过。最终重建 FD 与实测 `bds-timer-v1` FD 逐字节相同；本轮 5 个实验包全部哈希复验通过。
- 已记录实验不可直接重跑；runner 会拒绝覆盖一次性日志。若需要新实验，应新建经核对的 profile 和固定哈希。
- 后续已建立独立 thor loader 入口并完成 XNU 检查点实验，见下一节。通用手机脚本仍不得直接运行，参考平台的 `0xF0000000` 未用于 thor。

## thor loader 与 XNU 真机检查点（2026-11-02 续）

### 当前受控内存与载荷

所有新增 RAM 区仍在本机原生 Kernel 窗口 `[0xA8000000,0xB8000000)` 内；libfdt 固定保留区/重叠检查通过，不额外认领原厂 OEM VM、MTE、HYP 等保留区。

| 用途 | 基址 | 长度 | UEFI 类型 |
| --- | --- | --- | --- |
| loader payload（尾部保留 panic RAM） | 0xA8000000 | 0x1000000 | BsData |
| FD | 0xA9000000 | 0x800000 | BsData |
| UEFI 栈 | 0xA9900000 | 0x40000 | BsData |
| DXE 堆 | 0xAA000000 | 0x4000000 | Conv |
| XNU 独占窗口 | 0xAE000000 | 0xA000000 | LdData，不作为 free heap |

`xnuloader/thor_loader.c` 复用通用 Mach-O/Apple DT/返回代码，但以专用 EFI 配置表 handoff 选择 thor；不依赖 GOP，不进入参考平台 USB、日志分区或看门狗 SMC 路径。`THOR_BRINGUP` 强制禁止查找日志分区。此阶段只接受一份内核、`cpus=1` 和编译时固定的 checkpoint；`thor_boot.h` 校验 ABI、地址、大小、条目名、NUL 字符串及检查点。无厂商驱动、苹果身份或用户空间，使用 placeholder identity。

`ThorLoaderBds` 从同一个 FV 取压缩载荷，直接解压到 payload 预留区，通过真实 FV 设备路径装载 EFI 应用。最初 14,817,736 字节 RAW payload 的 `ReadSection` 返回 `EFI_OUT_OF_RESOURCES`，已用仅在该错误发生时复位的实验确认。跨卷 `GetSectionFromAnyFv` 会把底层错误掩盖为 NOT_FOUND，因此改为同卷接口。现在堆内只读约 3.96 MB 的 LZMA GUIDed 数据，使用 DXE 解压库实例直接解到预留 RAM，避免多个约 15 MB 副本。解压前检查输出/临时区大小，之后再次校验完整 payload。

### 已修正的返回上下文

- 保存/恢复 TTBR1，补齐两组栈银行；临时切 SPSel 时屏蔽 DAIF，纯汇编且不调用函数。重新开启 UEFI 翻译前先恢复双栈。
- thor 最后一次栈 cache clean 限在已映射的 `[SP,0xA9940000)`，拒绝 SP 不在核对过的栈区；不再盲扫栈顶外地址。
- 保存 AAPCS64 要求的 d8–d15 低 64 位；仅显式汇编启用 FP 指令。操作前临时开启 CPACR FPEN，结束恢复原值，兼容 UEFI 原先禁止 FP。完整 C 仍用 `-mgeneral-regs-only`。
- `loader_jump` 的 C 检查点原来无条件解析 `bootcpu`，但 checkpoint 10 位于 `PE_init_platform` 设置 `PE_state.bootArgs` 之前，导致空指针派生地址访问。现已加空指针保护；GIC 早期 quiesce 原已有未初始化保护。
- 返回页表新增 TG0=4KiB 校验，并在切 TTBR0 前显式将两张页表 clean 到 PoC；没有改为用户可访问映射，也没有移除地址范围校验。

真实返回汇编在 Unicorn 下覆盖 SPSel 0/1 × 原 FP 开/关四种组合、TTBR0/1、双栈、DAIF、GPR 与 d8–d15；系统寄存器/MMU 为模型，不能当作硬件证据。另有实际 C 函数前置条件测试 `tools/test-loader-early-return.py`，覆盖缺失/已设置 PE 状态、bootcpu、重复返回、TCR/TG0 与地址边界。`tools/test_loader_bds.py` 编译真实 BDS 源码，覆盖直接解压成功及 13 种失败、缓冲释放与 FV 路径；原 201 项平台/GIC 检查、14 项新版 shim 机器码检查继续通过。

### 真机结果

以下全部为固定哈希 profile 的一次性 `fastboot boot`。成功判据不只是 Fastboot OKAY：BDS 还检查 loader 返回状态、stage、result；实际内核检查点还必须返回 `reason=2` 和所请求的 `code`；新增 userspace 实验则要求正常定时返回及严格日志标记，见下文，否则关机或停住。无现场串口日志，结论来自受控源码/产物与返回信号，不外推到未测试硬件。

| profile | 到达位置 | 结果 |
| --- | --- | --- |
| loader-entry-v3 | 解压、PE LoadImage/StartImage、应用上下文/载荷校验 | 自动回 Android |
| loader-selftest-v1 / v2 | 不执行 XNU 的 MMU-off→return-stub→UEFI 自检；v2 含 SIMD/FP 权限恢复 | 自动回 Android |
| xnu-entry-v1 | checkpoint 1，start_first_cpu 最早入口 | 自动回 Android |
| xnu-checkpoint2-v1 | 早期异常向量与 OSLAR | 自动回 Android |
| xnu-checkpoint3-v1 | boot_args、内核双栈、初始页表 | 自动回 Android |
| xnu-checkpoint4-v1 | TCR/TTBR0/TTBR1/MAIR/VBAR，开启 MMU 前 | 自动回 Android |
| xnu-checkpoint5-v1 | 内核 MMU/cache 已开启 | 自动回 Android |
| xnu-checkpoint10-v1 / v2 | 旧 C 返回路径 | 120 秒无返回，用户手动恢复，不记为通过 |
| xnu-checkpoint10-v3 | 修复 PE 空指针/TG0/page-table clean 后，arm_init 早期重定位与参数复制 | 自动回 Android |
| xnu-checkpoint11-v1 | CPU 数据及 PE_init_platform(FALSE)，设备树/平台参数 | 自动回 Android |
| xnu-checkpoint12-v1 | 通用计时器事件流与单核拓扑 | 自动回 Android |
| xnu-checkpoint14-v1 | 启动线程、CPU bootstrap、早期时基回调（非时钟中断） | 自动回 Android |
| xnu-checkpoint15-v1 | 启动条目排序、参数/超时/锁初始化 | 自动回 Android |
| xnu-checkpoint16-v1 | timer-call 基础设施、CPU/缓存/调试信息识别 | 自动回 Android |
| xnu-checkpoint17-v1 | arm_vm_init 在独占160MiB物理窗口内完成 | 自动回 Android |
| xnu-checkpoint20-v1 | 无显示控制台、串口未枚举路径、预留 panic RAM 映射 | 自动回 Android |
| xnu-checkpoint21-v1 | GICv3 CPU 接口、虚拟计时器开启，IRQ仍屏蔽 | 自动回 Android |
| xnu-checkpoint22-v1 | machine_startup → vm_mem_bootstrap，VM 分配器引导返回 | 自动回 Android |
| xnu-checkpoint23-v1 | OSLOG、console、stackshot、sched_init | 自动回 Android |
| xnu-checkpoint24-v1 | MACH_IPC 启动阶段、machine_init、clock_init | 自动回 Android |
| xnu-checkpoint26-v1 | task/thread 初始化、load_context 切入 bootstrap 线程、创建 idle 线程 | 自动回 Android |
| xnu-checkpoint28-v1 | sched_startup、thread-call、早期 IOKit、EARLY_BOOT 启动阶段；spllo前 | 自动回 Android |
| xnu-checkpoint29-v1 | spllo 开放 IRQ 后立即返回 | 自动回 Android |
| xnu-checkpoint50-v1 | commpage、LOCKDOWN 启动阶段、kext bootstrap 清理；machine_lockdown前 | 自动回 Android |
| xnu-checkpoint51-v1 | machine_lockdown、启动 IOKit 匹配及 VM 限制；bsd_init前 | 自动回 Android |
| xnu-checkpoint53-v1 | BSD 凭据、缓冲、VFS、网络栈、自动配置、日历初始化；setconf/根挂载前 | 自动回 Android |
| xnu-checkpoint54-v1 | 从最小开源 Mach-O 挂载 mockfs RAM 根，根挂载循环返回 | 自动回 Android |
| xnu-checkpoint55-v1 | load_init_program 已装载 PID 1 并准备用户上下文，尚未进入 EL0 | 自动回 Android |
| xnu-userspace-v1 | 真正 EL0 PID 1；getpid/getuid/open/select/write、定时唤醒及5秒正常返回 | 自动回 Android |
| xnu-userspace-v2 | 同一路径连续 25 秒（25 次一秒计时唤醒）、两个标记，40 秒定时返回 | 自动回 Android |
| xnu-userspace-v3 | 同上，且只接受“标记→存活→定时返回”按此顺序出现 | 自动回 Android |
| xnu-userspace-v4 | 同一路径延长到 100 次一秒唤醒（20s/90s 两个存活标记）、110 秒定时返回 | 自动回 Android（运行器 120 秒窗口先超时，手机随后自己回来） |

checkpoint 10v3 至 21 使用内核 `build-artifacts/hakios-kernel-thor-early-return-v2.arm64`，14,817,600 字节，SHA-256 `1e8d184d117b0a7e5490ea8c92e5823b3ae1091838c656085f5e10a766aef663`。链接产物、Linux 根目录副本和 Windows 导出逐字节一致。`kernel-early-return-final-build.log` 记录完整构建；入口返回0，底层 make 仍只有原有符号导出集错误，没有放宽判据。中间仅加空指针保护、尚未加页表 clean/TG0 的 `hakios-kernel-thor-early-return.arm64`（`8881ea4e...`）未上机，不与当前内核混淆。原始 `b216...` 内核也保留，不覆盖。

最新通过镜像 `build-artifacts/thor-xnu-userspace-v3/thor-diag-boot-v4.img` 为8,404,992字节，SHA-256 `1114225719c8185592b2c7f7b4389e9df8f815054a6b10e50e696e67e741b4f5`。userspace-v1 `bb14a159...`、v2 `94cc5587...`、checkpoint53 `e48c680a...` 均保留为前阶段证据。先前 checkpoint14 镜像 SHA-256 `f357fcaee0d3a624e79f7c6e2f931d988515c1200d8f3844bb4ae318bd9f378f` 留档，不再代表当前源码。checkpoint 10v3 为 `328899ab...`，11 为 `58298f1f...`，12 为 `5904c63f...`；完整哈希和文件清单在各产物目录 `manifest.json`，相应原始结果在 `wsl-setup/thor-*-phone-test.json`，已有日志禁止重跑/覆盖。`hardware_boot_verified` 等打包时保守字段未回填修改。

当前 `THOR_BRINGUP_CHECKPOINT=60`（用户态实验标签，不是内核中的新返回点），`THOR_BDS_CHECKPOINT=0`（BDS 中间临时复位均关闭）。Windows 主源码、Linux 副本和 Mu 覆盖层已同步；Mu_Basecore 的 SEC/DXE 不带临时核心检查点，四个官方补丁保留。最后一轮预检电量100%、30.4°C，boot命令在13.797秒被接受，ADB在70.984秒回来，Android在86.125秒完成启动、仍 `_a`，无分区写入；扣除启动耗时即约57秒内核+用户态运行。未取得持久内核日志；失败导致 USB 完全断开时电脑无法发送重启命令，仍需用户实体电源键恢复。

### 新内核检查点与下一阻塞

`xnu/hakios.patch` 在 `osfmk/kern/startup.c` 新增 ARM64 限定的 22–29、50/51 返回点，在 `bsd/kern/bsd_init.c` 新增 52/53；只调用既有 `loader_checkpoint`，不跳过初始化、不更改安全/失败判据。25/27/52用于必要时细分，目前未分别上机；26/28/53的成功覆盖其前置正常路径。两个源码补丁都通过对展开树的反向 `git apply --check` 和位置断言。

| 内核文件（build-artifacts/） | 用于实测 | SHA-256 |
| --- | --- | --- |
| hakios-kernel-thor-bootstrap-checkpoints.arm64 | 22、23 | 31f3c305d4d14fa204e407b8081b969bdc6bb30538992ec711b9fa821574f603 |
| hakios-kernel-thor-thread-checkpoints.arm64 | 24、26、28、29 | 36989a674070b16a42231dbfc4ff125eb8654809b9f11a43da3e9883393e0a12 |
| hakios-kernel-thor-lockdown-checkpoints.arm64 | 50、51 | 895bb14acc90c33e99a16ba33fe59fea1bb37ba33fe69b222510fef3a2364a33 |
| hakios-kernel-thor-bsd-checkpoints.arm64 | 53 | 0d6ce32d5e2bedf5a93ecb791278b651a47c659cb9602d4e70c44eb0bc9a1e41 |
| hakios-kernel-thor-ramroot-checkpoints.arm64 | 54、55、userspace（当前） | ad932758718a33ca548a4cc54ad5d30135eda9dd04a0501aede2e8f7e926253e |

各内核均为14,817,600字节，导出前确认与新链接结果、Linux根目录副本逐字节一致，且哈希不同于前版；旧产物保留。完整增量构建日志依次为 `wsl-setup/kernel-{bootstrap,thread,lockdown,bsd}-checkpoints-build.log`，构建入口均返回0；底层仅原有符号导出集错误。loader/payload/BDS的固定checkpoint与本轮inputs同步构建，每个产物目录的4文件尺寸/hash均独立读回复验。前阶段输入 `/home/thorbuild/thor-xnu-checkpoint53-v1-inputs`；EFI SHA-256 `01df7c7848e558590d96a24ea3fbb9cc07e2efc4ac5a53549cb6b80b6e98c3b9`，payload SHA-256 `68c0b1e881215e340fb0e459d2a512d28a7d642a19854890a0352ac2f3c2dd4a`。

前阶段回归日志 `wsl-setup/thor-xnu-checkpoint53-final-regression.log`：201项实际平台/GIC C检查、生产早期C返回前提、当前handoff/payload、SPSel0/1×原FP开关四组合返回汇编、新内核入口机器码、3项PCD bootstrap、BDS定时事件成功/4失败及loader BDS成功/13失败、静态布局均通过。系统寄存器/缓存/MMU在仿真中仍是模型，不是硬件测试。14组实验包共56个manifest文件独立哈希/尺寸复验通过；源码、三个header、当前inputs/LocalPayload、Windows/Linux文档逐字节同步；当前内核与Linux根目录和链接结果一致。

无 framebuffer 时 `initialize_screen` 强制串口/零depth路径，不映射显示内存；无UART节点时 `serial_init` 返回0。panic日志只映射预留的 `0xA8F00000+0x80000`，不访问原厂持久日志分区。GIC路径只配置本核虚拟计时器PPI27；无其他CPU启动、无物理计时器访问。返回恢复虚拟计时器、ICC_PMR/IGRPEN1/BPR1等CPU接口状态，并非完整GIC状态快照，不能推广为任意长期内核运行后可恢复UEFI；当前只用于短时返回后立即复位。

### RAM 根与首个用户态进程（2026-11-02 续）

用户明确目标为“启动即可”，本轮不追求日常可用或全部硬件功能，但不把内核检查点称作iOS启动。已复用仓库现成的 `mockfs`：它把RAM盘中的单个静态Mach-O呈现为 `/sbin/launchd`，无需APFS容器、dyld或苹果用户空间。新增 `devices/thor/user-init.c`（16,480字节输出），只通过原始BSD系统调用确认PID=1/UID=0、打开 `/dev/console`，然后连续25次一秒 `select` 超时唤醒：第一次成功后写 `THOR EL0: pid=1 uid=0 write=OK\n`，第20秒再写 `THOR EL0: alive 20s\n`，之后继续睡眠；不退出PID1、不访问网络或磁盘。当前v3在真机上连续运行约57秒、两次计时唤醒均成功。

`build-thor.sh` 复用现有xnu-clang构建该开源程序，payload现在严格要求 kernel、ramdisk、固定cmdline、checkpoint四项各一次。ramdisk限制为32字节至128KiB的ARM64 Mach-O EXECUTE；总载荷仍不越过预留panic区。当前payload为14,834,272字节；现有loader把RAM根放在内核静态映射末端，继续执行独占160MiB窗口及剩余64MiB空间检查，没有扩展内存图。54/55使用固定 `cpus=1 rd=md0`；60使用头文件中的 `cpus=1 rd=md0 loader_return_after=40`。命令行由构建脚本从头文件的单一来源读取（曾因脚本与头文件分别写死5/40秒被 `test-thor-loader.py` 的逐字节比对拦下），其他任意参数、resident镜像、持久存储和USB模式仍拒绝。

新54返回点位于成功退出根挂载循环后；55位于 `bsdinit_task` 的 `load_init_program()` 返回后。userspace标签60没有对应内核checkpoint，必须真正运行到内核40秒thread-call返回：应用只接受 `reason=0/code=0`，并在内核上报的日志范围（起点须在XNU窗口内、长度≤1.5MiB）中按顺序找到用户标记、存活标记、`--- loader_return_after expired ---`，拒绝 `panic(cpu` 或panic buffer标记。顺序要求针对独立复核指出的弱点：原先只要求三者“存在”，理论上可能被别处的同名字符串满足；现在必须按写入顺序出现在同一缓冲区。失败仍走关机，BDS仅在应用成功时重启。没有现场UART或持久日志；真机结论来自固定哈希、该严格受控分支与自动返回，不能把单独的Fastboot OKAY当作证据。用户标记不在任何内核成功打印路径中。

| profile | 镜像SHA-256 |
| --- | --- |
| xnu-checkpoint54-v1 | 72431394ff1719bf59171017cc24e49be16f8e2c0da3e384e44f9b08a2189c8a |
| xnu-checkpoint55-v1 | f50ac7fd67f342aabef9ec5bd4afe7bf48e35003dcb6f80c4445b5aa26dc1c25 |
| xnu-userspace-v2 | 94cc5587c91ddaa2345e539964c3f7c0980785196ce95ff783d0f72ba18e35d9 |
| xnu-userspace-v3（当前） | 1114225719c8185592b2c7f7b4389e9df8f815054a6b10e50e696e67e741b4f5 |

当前inputs为 `/home/thorbuild/thor-xnu-userspace-v3-inputs`；EFI SHA-256 `fc919f8cb6d805754e48ba98a2e23f9e29aa2e53c5adb9122ca5903a6877f33b`，payload SHA-256 `8e4bac7feb1cfc22103c62395287fa8c54bb6e7dff93a90616e440614431cea0`。用户程序已单独导出 `build-artifacts/thor-user-init.arm64`，SHA-256 `845ed8f382489bfea449af2aa05f9483932df2474f3f2947d8eea74abc7aff3f`。新内核完整增量构建日志 `kernel-ramroot-checkpoints-build.log`；入口0、仅原有符号导出集错误，没有放宽判据，链接结果/根目录/Windows导出一致。旧53及其他实验未重跑或覆盖。

回归日志 `wsl-setup/thor-xnu-userspace-v1-final-regression.log`：201项平台/GIC C检查、生产早期返回、当前payload/日志标记与地址边界、4组合返回汇编、新内核入口、PCD/BDS和静态布局通过。新增 `tools/test_thor_init.py` 执行实际用户二进制，验证没有dyld/dylib依赖，并模拟成功、错误PID、错误UID、open错误、select错误；只有成功路径写标记，模拟不代替真机。三组新镜像各4个manifest文件均读回尺寸/hash通过；当前headers/inputs/LocalPayload与Linux副本一致。

这证明最小开源XNU+RAM根+EL0 PID1的短时启动闭环及单次计时唤醒/定时返回。**没有苹果iOS用户空间、SpringBoard或可见iOS界面**；显示/触摸/UFS等整机驱动仍缺失，持续抢占、压力和长期运行也未验证。48字节Android empty ramdisk只是boot封装；真正RAM根是上述开源Mach-O。没有刷写或挂载手机分区。

### 到“看得见、能操作”的启动还缺什么

独立只读复核（`commandcode/deepseek/deepseek-v4.1-flash`，只读、未操作设备）结合本仓库文档给出的排序结论，与本轮实测一致的部分：

1. **屏幕在 UEFI 侧，不在内核侧**。真机点屏是本机固件里的厂商 `DisplayDxe`（`thor-preflight/uefi-inf-catalogue/catalogue.json` 中 module 68）负责；当前自建 FV 只有 `ThorLoaderBds`（`thor.dsc`），所以现在必然无显示。thor loader 也未启用 GOP，`boot_args.Video` 为空。
2. **GPU 不是出画面的必需条件**（QEMU 纯软件 blit 即可显示），但需要 framebuffer 设备在用户态可见的接口；仓库现有的 `MiniIOMobileFramebuffer`/`MiniIOSurface` 可用，触摸则需把 `drivers/input/hakios.goodix.c`（redwood 硬编码）换成 thor 参数。
3. **开源侧没有 GUI 用户态**。仓库 `userland/src/` 无窗口服务；`docs/concepts/architecture.md` 把第 6 层写成“Darwin 16.5（自带 IPSW）或开源 `hello`”。因此“看得见的 iOS 界面”必须用到苹果用户空间，而它只能由用户自备 IPSW，项目本身既不携带也不下载（`LEGAL.md`、`sysimage/unpack.sh`）。`docs/legal-review.md` 将该做法明确归为“灰色且对使用者构成苹果许可违约”，所以不把它当作可默认执行的下一步。
4. 复核同时指出的两处文档漂移已修：头文件/脚本的 5 秒与 40 秒不一致（已改为单一来源并在构建中逐字节校验），以及上文新增的顺序判定。另有一处仍待改：`devices/thor/device.conf` 的 `cpu missing` 字样与已开启的 CPU 识别不一致。
5. 需将“点屏”选型的规模说清：本机固件目录里 `DisplayDxe`（module 68）的 DEPEX 要求 10 个协议，提取出的 93 个模块里没有一个提供这些协议（GUID 均未命中）。也就是说，把厂商显示链搬进自建 FV 不是加一个模块，而是要把这 10 个协议的生产者（面板/PMIC/SPMI/I2C/时钟一类）一并接齐；固件二进制仍留在仓库外。这一步尚未开始，也未估算改对偏差。

### 显示实验 v1：用 bootloader 的 splash framebuffer 画内核文字

思路：不搬厂商显示协议链，直接用 bootloader 已经点亮的 framebuffer。本机 DT 证据：`/reserved-memory/splash_region` 为 `0xb8000000 + 0x2b00000`，恰好紧贴 XNU 窗口上沿；面板时序节点 `qcom,mdss_dsi_l1_38_0c_0a_dsc_cmd` 的分辨率为 `0x5a0 x 0xc80`（1440x3200），32bpp、行跨 5760 字节。

改动：`thor_boot.h` 新增 `THOR_VIDEO_BASE/WIDTH/HEIGHT/STRIDE`；`loader.c` 在 `#ifdef THOR_VIDEO_BASE` 下把 `boot_args.Video` 填为该物理地址并置 bit0（告诉 `initialize_screen` 这是物理地址、由它自己映射），`v_display=0` 即文字模式。不新增驱动、不写任何闪存。

源码层验证：`PE_initialize_console(kPETextMode)` → `initialize_screen` 在 bit0 时走 `ml_io_map_unmappable(0xb8000000, 18.4MB, VM_WIMG_WCOMB)`；文字控制台真正的开启发生在 `kernel_bootstrap_thread` 的 `initialize_screen(NULL, kPEAcquireScreen)` → `gc_enable(TRUE)`；`debug=0x8` 且 `serial_init()` 返回 0 时 `PE_kputc` 落列 `console_write_unbuffered`，所以内核日志会画到这个 framebuffer 上。

真机：`xnu-display-v1`（镜像 SHA-256 `f3839b381ae33845bd213132240e037c104bf24f5e7de58b74d7126da9518a6a`）正常回 Android（86.109 秒完成启动，与未开显示的 v3 相差无几），说明 18.4MB 映射与写入未报错。

**已确认点亮（2026-11-02，用户现场照片）**：同一镜像以 `xnu-display-v1b` 重跑一次供目视（完跑 86.203 秒回 Android），用户拍照确认：屏幕黑底白字，内容是内核日志滚动，说明面板仍由 bootloader 的 MDSS 时序扫描、我们写入的像素可见。这是本项目第一次“看得见的启动”。照片同时暴露两个待调点：文字只占屏幕上部/左部一块区域（未铺满 1440x3200），以及中部有一团密集重叠字符，可能是行跨或重绘范围与实际 framebuffer 几何不一致；这两点尚未测清，不归因。

### 关于看门狗与“持续运行”证据的澄清（重要）

先前的担心是：40/110 秒实验如果被看门狗复位，也会表现为“回到 Android”，与内核按时返回无法区分。核对源码后否定：`loader.c` 的 `wdt_arm()` 开头就是 `if (PLAT != &platform_redwood) return;`，而 thor 用 `platform_thor`，所以 `wdt_armed` 恒为 0，`wdt_set_ms()` 不执行、cmdline 也不会追加 `hv_wdt_pet=1`。thor 上既没有我们的看门狗，也没有内核喂狗。因此离开内核的只有三种可能：定时返回、panic（→BDS 关机，手机不会回 Android）、halt。手机回 Android 且验收分支通过，只能是定时返回。

这同时修正了 v2/v3 “连续约 57 秒”的表述精度：那两次是 40 秒定时器触发后返回；真机书面时间记录（6.1/13.8/71.0/86.1 秒）与 110 秒定时器返回一致，但受 ADB 轮询粒度影响，不作秒级结论。

### APFS 根卷从 RAM 挂载成功（2026-11-02）

参考仓库 `ios-alioth/boot/root.apfs` 是有效 APFS 容器（NXSB，10.4 MiB）；用仓库的 `tools/apfs/mkapfs.py` 另做了一个 4 MiB、单卷 `thor` 的测试容器。为装下它，内存布局扩大到 payload 32 MiB（`0xA8000000+0x2000000`，panic 区随之到 `0xA9F00000`）、FD 移到 `0xAA000000`、栈 `0xAA900000`、堆 48 MiB；先以原有用户态实验复验新布局仍能启动（真机 140 秒返回），再上 APFS。

真机 `thor-apfs-v4`（镜像 SHA-256 `750b8175e03bfa427b90b1fc95bc159165b8407c2e7dcc8c914de364234cddbc`）照片证据：

```text
BSD root: md0, major 1, minor 0
apfs: volume 0 "thor" of container 0 (at 0 MB): 1 files, 2 directories, 6 blocks of 4096 used
IOSecureBSDRoot: the slower cores started too: 1 processors running
```

即：苹果的 APFS 实现能在 thor 上把 RAM 中的容器挂成根。该版为诊断构建（`-DTHOR_APFS_REQUIRE_MOUNT=0`，挂载后 `hold_ms=90000` 停留供拍照），验收只检查检查点 54，**不**作为“挂载验收通过”的证据；下一版恢复真实校验。

过程中修正了两个自己的错误：（1）同步 Windows 头文件时把检查点从 54 覆盖回 60，导致两轮“APFS 实验”实际测的是用户态（手机被关机后由用户手动开机，造成“已返回 Android”的假象）；（2）`hold_ms` 行尾带注释使 `sed` 提取不到，命令行退回到不带停留的旧值。现在命令行只从头文件单一来源提取，并加上了提取失败的硬失败。

### 参考根卷的实际内容与“启动 iOS”的结论（2026-11-02）

用仓库的 `tools/apfs/verify.py` 读出 `ios-alioth/boot/root.apfs`（10.4 MiB，119 项 / 99 文件 / 38.7 MB 内容，APFS 压缩）：`/sbin` 下只有 **`/sbin/init`（52 KB，开源 init）**，没有 `/sbin/launchd`；`/bin` 是 torch_test、metal_dev 等测试程序；`/lib` 是 libredwood*.dylib；`/LaunchDaemons` 是 plist；没有 `/usr`。也就是说这个“精简根”本身不含 iOS 用户态，参考仓库的完整界面依赖它自带交付包里的 2.32 GB `system.apfs`，而那个卷只能从用户自备的 iOS 16.5 IPSW 解出（`sysimage/unpack.sh`）。

thor 上的实测次序：APFS 容器可挂成根（见上节照片）；换用该参考根卷后（检查点 55，期望 `/sbin/launchd`）没有回到 Android，手机黑屏关机。`/sbin/launchd` 不存在，`load_init_program` 会在尝试 `init_programs` 后 panic，panic 路径里的 PSCI SYSTEM_OFF 直接把机器关掉，所以 BDS 的“失败定格”没有机会执行、屏幕也留不住日志。这一推断尚未用日志证实。

另记一次设备异常：连续实验后手机出现按电源无反应、USB 也完全枚举不到的状态（含 9008 也没有）；插充电器等待后正常开机（电量 100%、AC 供电、32.5°C、`_a`）。全程只用 `fastboot boot`，没有分区写入；此后不再连续盲跑。

### iOS 16.5 系统卷（2026-11-02，用户授权下载）

用户要求并由其确认后，下载了苹果官方 CDN 的 `iPhone10,3,iPhone10,6_16.5_20F66_Restore.ipsw`：

| 项 | 值 |
| --- | --- |
| 字节数 | 6,165,698,198（与仓库 `fetch-firmware.sh` 及 `sysimage/unpack.sh` 的期望一致） |
| MD5 | `f87b4bd6f3c86fb174ce017b5a5ca97b`（本机校验相同） |
| 来源 | `updates.cdn-apple.com`（HTTP 200，Content-Length 同上） |
| 本地路径 | `E:/IOS/firmware/iPhone10,3,iPhone10,6_16.5_20F66_Restore.ipsw` |

随后在 Linux 副本执行 `sysimage/unpack.sh`（rootfs 2.9G、cryptex 26M、App cryptex 11M、dyld 缓存 2.6G）与 `REST=1 userland/build.sh`，得到：

| 产物 | 字节数 | 说明 |
| --- | --- | --- |
| `userland/root.apfs` | 4,194,304 | 精简引导卷；`/sbin` 只有开源 `/sbin/init`，无 `launchd` |
| `userland/system.apfs` | 2,476,716,032 | iOS 16.5 系统卷；7z 23 可读，条目日期 2023-05-13，含 `System/Library/...` 与 launchd/backboardd 相关组件 |

这些是苹果的版权内容，只在本机用于测试，不提交、不再分发。**当前 thor 仍无法启动它**，原因是传输/存储通道，不是镜像：

- boot 镜像上限 768MB，我们的 payload 只有 32MiB，RAM 窗口 160MiB；2.3GB 不可能经由现有路径进内存。
- thor loader 的 USB 下载通道（参考仓库的 `xl ramdisk`）在本移植里被禁用，且没有为 thor 写 UDC/PHY。
- 内核没有 thor 的存储驱动。本机 DT 的 UFS：`ufshc@0x1d84000`（+0x3000，另有 0x1d88000/0x1d90000）、PHY `ufsphy_mem@0x1d80000`、compatible `qcom,ufshc` / `qcom,ufs-phy-qmp-v4-cape`；仓库里的 `drivers/storage/hakios.ufs.c` 是 redwood（SM8250）版本，需要针对 cape PHY 与控制器版本适配。

### 存储第一次尝试：单独装入厂商 UFSDxe 后未返回（原因未定）

本机固件的 93 个提取模块里有 `UFSDxe`（DEPEX 为空）、`ClockDxe`、`RpmhDxe`、`SPMI`、`PmicDxe`、`PmicGlinkDxe`、`DALTLMM`、`I2C`、`UsbDeviceDxe`。于是把 `UFSDxe` 作为一个二进制 INF（`PE32|001.efi`、`DXE_DEPEX|000.depex`）加入 thor 的 DSC/FDF，`check_layout.py` 加了显式的厂商白名单（默认空，只允许逐个声明）。

结果：构建、打包、`fastboot boot` 都正常，但真机在 150 秒内没有回到 Android。此前据此判断“卡在 DXE、UFSDxe 不能单独工作”，证据不足；2026-11-03 又发现同一布局下 loader 的栈范围过时，会在进入内核前主动请求关机（见下节）。没有该次运行的阶段日志，不能确定实际停点或厂商驱动是否初始化成功。已回退：从 DSC/FDF 移除该模块、白名单恢复为空、BDS 恢复“失败即关机”，并重新构建了干净镜像 `thor-clean-v1`（SHA-256 `db4668af81a6a63520be7bbb23700ed8cb61fe9e2fcfca4e6fd118df231be4c4`）。

存储的后续方案仍待验证：复用厂商驱动需要核实协议、配置及硬件初始化环境；内核自带 UFS 则需要适配 SM8450/cape PHY、时钟与供电。下一步先恢复不含厂商驱动的启动基线，不能从这一轮的“未返回”直接选择或排除任何方案。

### 存储第二次尝试：ABL 之后 UFS 是否还活着（只读探针，未证实）

在 `bsd_init` 里加了一个只读探针：`ml_io_map(0x1d84000, 0x3000)` 后读 CAP/VER/HCS/HCE/IS 五个寄存器并打印 `THOR UFS: …`，随后 `loader_checkpoint(56)`，应用侧要求日志含该标记且 code=56。

真机 `thor-ufsprobe-v1`（镜像 SHA-256 `79afd8f7d5256e7a109df3cd2e572a89474fd1b1b2278f6afadda8b0ca273ebc`）在 150 秒内没有返回、手机再次关机。可能是读取未上电控制器触发的异常，也可能是标记未命中；因为没有日志通道，**两种可能都未被排除**，不记作“UFS 不可用”的结论。

随后把探针改成必须显式 `ufsprobe=1` 才执行（默认不跑），重建内核（SHA-256 `08a92806533659bdf57d5292c706e8de7ba090f471be7dc876b3321506485097`）并重建干净镜像 `thor-clean-v2`（SHA-256 `b942c1c2ee98332336c11b2f2b1ed35914a994bc02e94d4238e2feaa5eecc410`）。该干净镜像已于 2026-11-03 上机复验：`fastboot boot` 接受，但 200 秒内未回 Android；随后 ADB/Fastboot 均未枚举到设备。只执行这一次，没有盲重试。

### 接手复核：16 MiB FD 扩容遗漏了 loader 栈边界（2026-11-03）

发现确定的软件配置不一致：DSC、MemoryMap 和实际 BUILD_REPORT 都将 UEFI 栈设为 `[0xAB800000,0xAB840000)`，而两个 `ThorBoot.h` 仍限定 `[0xAA900000,0xAA940000)`（旧范围落入扩大的 FD）。`loader.c:jump_to_kernel` 在真正跳入 XNU 前检查当前 SP，越界就调用 `EfiResetShutdown`；因此使用新配置的栈会被拒绝。这是旧实验失败的明确替代路径，不是历史每次实际停点的运行日志。

已修复两个头文件，保持栈边界检查；`check_layout.py` 新增 handoff 与 MemoryMap 的 payload/kernel/stack 一致性校验，新增 `test_handoff_layout.py` 并纳入构建。回归测试先在旧头文件复现失败，修复后 4 项通过；旧/新实际 `thor-loader.obj` 的栈检查机器码在 Unicorn 中跑了 12 个用例，旧版对 `0xAB83F000` 走关机路径，新版接受，新旧各自上下界仍受保护。此仿真在 MMIO/系统寄存器生效前停止，不能代替真机验证。

新产物：`E:/IOS/build-artifacts/thor-stackfix-v1/thor-diag-boot-v4.img`，16,793,600 字节，SHA-256 `3cdee264f8326a05a329600e6b1d3efeed33ba64bb7886bbd31a4eec8e369de9`。使用原 `08a928...` 内核，checkpoint 60、110 秒定时返回、20/90 秒用户标记，UFS 探针关闭且无厂商模块。payload 与 clean-v2 逐字节相同，只更新 loader/FV；4 个 manifest 文件回读尺寸与哈希均通过，5 份当前头文件相同，历史快照未覆盖。构建、handoff、PCD/BDS、14 项引导段机器码、4 组合返回汇编、内核早期入口和 PID1 的 5 种 syscall 模拟分支均通过。

该修正版已真机复验通过。用户恢复 Android 后，仅执行一次 `--profile thor-stackfix-v1 --wait 200 --run`：预检电量 100%、30.0°C；12.625 秒临时启动获接受，139.047 秒 ADB 恢复、154.047 秒 Android 完成启动，槽位仍 `_a`、bootreason 为 `bootloader`。之后只读检查确认 `sys.boot_completed=1`、电量 100%、31.4°C、AC 供电。没有人工恢复请求或重复启动，没有分区写入。

本次恢复了 16 MiB FD 布局的开源用户态基线；按该固定哈希镜像的 loader/BDS 验收逻辑，需按序命中 PID1/20 秒/90 秒/110 秒定时返回标记、无 panic 且正常返回，才请求冷重启；失败则关机。没有导出本次内核原始日志，runner 的 `bds_execution_proven` 仍保留保守默认值，不改写原记录或声称看见了日志原文。此结果不是 UFS 测试，也不是苹果用户态或 iOS 界面启动。该一次性 profile 已消耗，禁止复用；后续任何新实验须独立 profile。当时 checkpoint 56 的默认命令行还缺少 `ufsprobe=1`；后续已补显式分支和日志边界检查，见下节。

两项独立只读复核使用 `openai-codex/gpt-6.1-sol`，确认栈不一致及存储结论证据不足；厂商协议/PCD 闭包、UFS 寄存器实际状态均未验证。构建日志：`E:/IOS/wsl-setup/thor-stackfix-v1-build.log`；此前失败基线日志：`thor-clean-v2-phone-test.json`；本次成功真机日志：`thor-stackfix-v1-phone-test.json`。

### 向 iOS 界面推进：UFS 五寄存器探针未返回，改为映射分段诊断（2026-11-03）

用户目标仍为真机真实 iOS 界面，不以文字控制台、自动重启或模拟器替代。现有系统卷包含 `/sbin/launchd`（stage0）和 `/sbin/launchd.darwin`；stage0 还需将小引导卷 `/dev/md1` 挂到 `/redwood` 后运行 init。参考脚本的 `fastboot oem ramdisk` 是 **xnuloader 自己的 USB 服务**，不是原 ABL 命令：先等待 `product: xnuloader`，再上传系统卷。thor 当前没有该 USB 实现或已核实的大 RAM resident 窗口，因此不能照搬参考脚本。UFS/USB 系统卷通道、足够的内存布局及图形桥接仍未验证，没有启动 launchd/SpringBoard 的证据。

本轮唯一真机实验 `thor-ufsprobe-v2`（16,793,600 字节，SHA-256 `8056e0fc27be52c29c7b015b405fc5336526134abcc892044dd51f8dd791cdd1`）：保留正确栈和原 `08a928...` 内核，checkpoint56 的实际命令行已逐字节确认是 `cpus=1 rd=md0 ufsprobe=1`；验收要求 XNU 窗口内有 `THOR UFS: cap=` 而不是 `map failed`，并拒绝 panic。预检 100%/31.8°C；14.000 秒临时启动获接受，但之后 150 秒内未回到 Android，ADB/Fastboot 均无设备。已停止，不连续重试。尚无原始内核日志，不能判断是映射、寄存器读取、异常返回还是校验失败，更不能记作“UFS 断电”的结论。未装入厂商驱动，未写手机分区。

随后离线完成两项修复：

- `bsd_init.c` 新增 `ufsprobe=2`：仅 `ml_io_map(0x1d84000,0x3000)`，非零时打印 `THOR UFS: mapped`，随后 checkpoint56；完全不解引用设备地址。原 `ufsprobe=1` 的五寄存器读保留，只能显式开启。
- 返回日志改为在 `compose_logs`/控制台读取前检查 XNU 物理窗口和长度；无效即拒绝，保留早期检查点的空日志及 selftest 兼容性。该保护只针对日志，不宣称已覆盖 recording/sound 等全部返回元数据。对应实际 C 代码在主机测试了 6 种边界；实际 BSD 探针提取测试覆盖关闭、模拟五次读取、映射失败，以及模式2返回不可读地址1仍不解引用这4种情况。

还修复了历史 `bsd_init.c` 的 CRLF：行尾规范为 LF，实际改动已同步进 `xnu/hakios.patch`，整份补丁反向 `git apply --check` 通过；未用大段换行差异替代逻辑补丁。新内核 `hakios-kernel-thor-ufsmap.arm64` 为14,817,600字节，SHA-256 `f2092f84d6bb1bbcd1038b7fc308ee2ffd9bef9b36028adcbbe364b6814aee9e`。

本次测试镜像 **`thor-ufsmap-v2`**：`E:/IOS/build-artifacts/thor-ufsmap-v2/thor-diag-boot-v4.img`，16,793,600字节，SHA-256 `e1bf1f199fa17f4b0cf03f69e05bb1bbd494e7df1302795c7d9a57f630666b90`。源码、5份头文件和 LocalPayload 为 checkpoint56 / `ufsprobe=2`；此前离线构建及回归通过，中间的 `thor-ufsmap-v1` 未上机。

用户恢复 Android 后，仅运行一次授权的 `--profile thor-ufsmap-v2 --wait 150 --run`。前检100%/29.0°C，槽位a；12.844秒临时启动获接受，之后150秒内未返回，记录结果为 `no_completed_android_boot_within_150_seconds`。事后 ADB/Fastboot 均无设备，已停止重试。**该版本未通过返回验收，profile 已消耗，不能复用。** 因无原始内核日志，不能据此断定 `ml_io_map` 本身失败、检查点未到达、日志校验失败或 UFS 断电；只映射版本同样未返回，已不足以将前次失败直接归因于设备寄存器读取。本轮未改代码或构建新版本，未装厂商驱动、未写分区。下一步需先恢复手机；后续新诊断方案另行确认。

独立只读研究使用 `openai-codex/gpt-6.1-sol`：确认参考纯 RAM 路线需要 loader USB 和大内存；厂商 UFSDxe 还请求配置 Shim、DTBExtn、HWIO 的 UFS/ICE 映射及 SMMU/时钟/供电环境，且存在分区/描述符配置写入路径，入口可达性未完成验证，故没有贸然装入。最终分段诊断源码经只读复核，未发现新增设备寄存器访问或存储写入；该复核不是硬件认证。

证据：`wsl-setup/thor-ufsprobe-v2-phone-test.json`、`thor-ufsprobe-v2-build-retry.log`、`kernel-ufsmap-build-retry.log`、`thor-ufsmap-v2-build.log`、`thor-ufsmap-v2-phone-test.json`。目前手机不在 ADB/Fastboot，需用户恢复；整个 iOS 界面目标仍未完成。将系统卷写入任何手机分区前仍须单独明确确认。

### 检查点日志修复、UFS 状态照片与 SMMU 只读路由诊断（2026-11-03）

发现并复现了确定的软件日志缺口：正常 `loader_return()` 会将 BSD msgbuf 汇入返回日志，但 `loader_checkpoint()` 原先直接跳回。`printf` 成功标记可能只在消息缓存中，导致验收缺失并关机；因此此前 map/probe 的未返回不是映射/供电失败证据。修复仅对命中的 BSD 检查点52..56收集 msgbuf，保留 stub/reentry 检查，早期检查点完全不访问 BSD 状态，不调用通用硬件 quiesce。新增 `tools/test-loader-checkpoint-log.py` 先复现旧失败，修复后17项通过：各晚期点、消息缓存环绕、空/非法状态、panic、早期状态和 reentry。这里的环绕测试是 BSD msgbuf，不宣称覆盖真实 loader 日志满容量。

修复内核 `hakios-kernel-thor-checkpoint-logfix.arm64` 为14,817,640字节，SHA-256 `607c890de454caec438b6ceb15bc525b859557a9c349a6a1f4b05afe0c71f487`；Windows、Linux xnu/files 与实际编译树逐字节一致。`thor-ufsmap-v3`（镜像 `89f708d2a711c01f913af79358b5a4335f50f50cc10cd78d0ab8e2e0e1a75ed5`）真机30.375秒恢复ADB、45.453秒Android完成启动；`thor-ufsprobe-v3`（镜像 `5b8afe8f34453d40dd0032fb2d64f7da583968bcdd646e83cff589e574b257fc`，只读5寄存器）30.641秒恢复ADB、45.641秒完成启动。按固定镜像返回验收支持映射和寄存器读取已执行，不代表读盘可用。没有导出这两次原始内核日志。

为获取实际值，经用户确认现场拍照，新增 `ufsprobe=3`：保留五寄存器读，再只读 UTRLBA/U、UTRLRSR、UTRLDBR、IE、UTMRLDBR，避开read-to-clear的UIC错误寄存器；屏幕打印后在checkpoint56之前停留90秒。`thor-ufsphoto-v1`（镜像 `02379e289b4dd27eb5eb129d82693e05a55c3629b75d60c7355140c446a70948`；内核 `17d00e5ee49e555d0f1e8012c064df22064de87bf8ba3b26deb3538b75118714`）121.219秒恢复ADB、136.391秒Android完成启动。

用户两张照片已保存在 `E:/IOS/wsl-setup/thor-ufsphoto-v1-user-{1,2}.jpg`，局部放大也保留。清楚可读：VER=`0x300`、HCS=`0x10f`、HCE=`1`、IS=`0x408`、UTRLRSR=`1`、UTRLDBR=`0`、IE=`0`、UTMRLDBR=`0`。支持“控制器启用、设备在场且传输列表运行/空闲”，不是“UFS未初始化”。CAP候选`0x1587031f`、列表地址候选`0x00000000ff12c000`仍有模糊字符，**不能据照片硬编码访问地址**；后续代码应从寄存器重新读取并先核实DMA地址域。结构化人工判读及限制见 `thor-ufsphoto-v1-register-evidence.json`。

本机DT再经fdtget确认：UFS `iommus=<0x5b 0xe0 0>`；phandle0x5b指向`/soc/apps-smmu@15000000`，主寄存器范围`0x15000000+0x100000`。旧列表可能是IOVA而非PA，未确认前不读旧列表RAM、不换表、不响doorbell。独立只读复核也指出现有 native UFS 驱动假设PA=IOVA，且恢复路径存在超时后仍换表的风险，不能原样启用；这些既有风险本轮未修改。

随后新增 **`ufsprobe=4`**：仅映射SMMU首4KiB，只读CR0、ID0/1，按ID0.NUMSMRG有界扫描SMR/S2CR并输出SID0xe0全部匹配项；支持普通/EXIDS有效位和mask规则。没有SMMU detach、TLB/页表/描述符/doorbell写入。定义对照Linux v5.10 `arm-smmu.h`，本地保留 `wsl-setup/arm-smmu-linux-v5.10.h`。实际BSD源码提取测试共15种情形通过，包括只读快照、停留上限、SID掩码、EXIDS、无匹配/无映射/不支持匹配；快照不是原子读取。整份hakios.patch反向apply检查、17项日志回归、handoff/BDS/布局与引导段机器码均通过。

`thor-ufssmmu-v1` 镜像16,793,600字节，SHA-256 `aef52c1248474748cee6022f5ff79228f3ab9b80e2a1ca5400cb0eae073c23e1`；内核SHA-256 `550bb3e1bfc1fc046ad578be354ffa11313b4843f18d458e17e8264c5f7cd5dc`。实际载荷`cpus=1 rd=md0 ufsprobe=4 hold_ms=90000`、checkpoint56，4个manifest文件及5份头文件校验一致。真机前检100%/31.4°C，14.078秒临时启动接受，120.406秒ADB恢复、135.375秒Android完成启动，槽位`_a`。**该阶段当时等待SMMU照片，后续已取得并见下节；验收仍只要求UFS cap标记，自动返回不单独证明SMMU路由内容。** 下一步按S2CR的type判断bypass/translate/fault；零匹配不能直接认作bypass，更不能据此证明新DMA内存可达。

用户报告第二次没拍到并明确要求重跑后，以独立一次性观察profile **`thor-ufssmmu-v1b`** 重跑同一已校验镜像一次，未改内核或载荷、未覆盖原日志。前检85%/27.6°C，13.969秒临时启动接受，120.094秒ADB恢复、135.047秒Android完成启动，仍为`_a`、bootreason=`bootloader`。只运行一次，无分区写入；新profile也已消耗。该次路由照片后续已取得，见下节；不能从自动返回本身推断匹配项。证据：`E:/IOS/wsl-setup/thor-ufssmmu-v1b-phone-test.json`。

Android只读检查另外确认：shell是KSU uid0；CONFIG_KEXEC/CONFIG_KEXEC_FILE/CONFIG_DEVMEM未启用，PTDUMP_DEBUGFS未启用，没有直接RAM读回接口；未降低kptr限制、未关闭保护、未载入模块或修改ramoops。Android当前UFS逻辑块大小4096、规格0x0310、SMMU组3类型unmanaged，仅为Android运行时事实，不能代替ABL交接后的地址域证明。

上述每个profile均只临时启动一次，已有日志后不可复用。所有测试无分区写入、无槽位切换；手机已自动回到Android，iOS用户态/界面仍未启动。证据：`wsl-setup/thor-{ufsmap-v3,ufsprobe-v3,ufsphoto-v1,ufssmmu-v1}-phone-test.json`，各构建日志和用户照片。这一阶段源码/LocalPayload为mode4，后续已推进mode5，不与mode1/mode3/用户态基线快照混用。

### SMMU 路由确认及首次上下文诊断（2026-11-03；后续补拍见下节）

用户提供的`thor-ufssmmu-v1b`清晰照片已保存为`wsl-setup/thor-ufssmmu-v1b-user-photo.jpg`，旋转版及`thor-ufssmmu-v1b-register-evidence.json`一并保留。可清楚读出CAP=`0x1587031f`、本轮列表IOVA=`0x00000000ff12d000`、CR0=`0x270406`、ID0=`0x4c017e71`、ID1=`0x6000004b`、SMR0=`0x800000e0`、S2CR0=`0`、matches=1、extended=0。SID0xe0路由设置为translate、上下文0；寄存器页大小4KiB，128页偏移，NUMCB=75，GR1与CB0寄存器基址分别推导为0x15001000和0x15080000。**寄存器页大小不等于翻译页粒度，路由translate也不单独证明SCTLR.M或页表identity。** 列表地址每轮可能变化，不能用照片值硬编码访问RAM。

下一诊断新增`ufsprobe=5`：扫描结束后仅当唯一匹配、TYPE=0且CLIENTPD=0才考虑读取context；要求`bank < NUMCB <= pages`和`2*pages*page_bytes == 0x100000`，保证两个完整4K映射落在本机DT的1MiB SMMU范围内。映射成功后仅打印CBAR/CBA2R、SCTLR、TCR/TCR2、TTBR0/1高低32位；没有页表RAM访问、描述符读取、ATS/TLB写、SMMU修改或读盘命令。TTBR高低值非原子快照。实际代码主机回归扩展到26项，包括CLIENTPD、64KiB寄存器页、bank74/75、多匹配和映射失败；另外遍历8292种获准布局组合，所有4K范围和GR1偏移均不越界。独立只读复核为`openai-codex/gpt-6.1-sol`，没有发现该范围的阻断遗漏；模拟不代表硬件证明。

内核`hakios-kernel-thor-ufsctx.arm64`：14,817,640字节，SHA-256 `fc153a058e7c408e0bc82968b7f7ac5e61d33532a2ae68f60f50896a67c426df`。镜像`build-artifacts/thor-ufsctx-v1/thor-diag-boot-v4.img`：16,793,600字节，SHA-256 `a3aedd7581951e702bbe0c832786f3304a18a79333ab8288179a7e4e7e0af00c`。载荷逐字节确认`cpus=1 rd=md0 ufsprobe=5 hold_ms=90000`、checkpoint56；4份产物哈希及5份头文件一致，整补丁反向apply检查通过。

本轮只临时启动一次，前检89%/30.7°C，14.078秒boot接受、120.235秒ADB恢复、135.172秒Android完成启动，槽位仍_a。用户随后照片已保存为`wsl-setup/thor-ufsctx-v1-user-photo.jpg`：画面为更早的内核初始化，**未包含THOR SMMU/CB/TTBR诊断行**，所以初跑时context值未知（后续v1b补拍已取得，见下节）。已保存`thor-ufsctx-v1-photo-evidence.json`；不从自动返回推断这些值或断言读取失败（验收仍仅要求UFS cap标记）。收到该照片后没有自动重跑。需要同次更晚的照片，若没有则补拍前由用户确认重跑；提示应为“等日志停止滚动，拍最下面的THOR SMMU行”，不是刚亮屏即拍。

最新源码/LocalPayload为mode5，不与mode4快照混用；全部已运行profile均已消耗。当前手机在Android，尚未读盘、尚未启动苹果用户态或iOS界面，无分区写入。日志：`kernel-ufsctx-build.log`、`thor-ufsctx-v1-build.log`、`thor-ufsctx-v1-phone-test.json`。

### 上下文补拍完成：stage 1 未启用、stage 2 bypass（2026-11-03）

用户明确要求仅重跑一次后，新增独立观察profile `thor-ufsctx-v1b`，复用原v1镜像与SHA-256 `a3aedd7581951e702bbe0c832786f3304a18a79333ab8288179a7e4e7e0af00c`，没有重建或覆盖原记录。前检90%/32.2°C；13.954秒接受临时启动，接受约20秒后按既有时序发出预计停留窗口拍照提醒（主机不能直接观察屏幕）；120.094秒ADB恢复，135.204秒Android启动完成，仍_a。事件恰好一次temporary_boot_command；没有额外重跑、写分区或切槽。结果为`wsl-setup/thor-ufsctx-v1b-phone-test.json`，控制台为`thor-ufsctx-v1b-console.log`。

用户两张照片已保存为`wsl-setup/thor-ufsctx-v1b-user-{1,2}.jpg`及旋转版。图1裁掉了诊断行左端；**图2完整覆盖上下文配置行，不再需要为这些字段补拍**。人工判读和限制为`thor-ufsctx-v1b-register-evidence.json`，局部放大为`thor-ufsctx-v1b-register-crop.png`。本轮UFS：CAP=0x1587031f、VER=0x300、HCS=0x10f、HCE=1、IS=0x400、UTRLBA=0x00000000ff12f000、RSR=1、DBR=0、IE=0、TMDBR=0。SMMU：CR0=0x230406、ID0=0x4c017e71、ID1=0x6000004b、SMR0=0x800000e0、S2CR0=0、matches=1、extended=0。**CR0和列表地址属于本轮，不能混用前轮0x270406/0xff12d000。**

上下文0：CBAR=0x1f000、CBA2R=1、SCTLR=0x0a9f00e0、TCR=0、TCR2=0x60、TTBR0=TTBR1=0。CBAR.TYPE=1表示stage-1 translation / stage-2 bypass配置，CBA2R.VA64=1，但SCTLR.M=0，因此该上下文未启用stage-1页表翻译。不能仅凭S2CR.TYPE=translate就认定正在走页表，两个零TTBR也不是单独的失败证据。

已读取完整`ARM IHI0062C`（2013 Beta、SMMU v2通用架构参考，不是本机实现手册），本地`wsl-setup/arm-ihi0062c.pdf`，来源镜像 `https://kib.kiev.ua/x86docs/ARM/SMMU/IHI0062C_system_mmu_architecture_specification.pdf`；亦交叉读了Arm官方早期修订 `https://documentation-service.arm.com/static/5f900cc0f86e16515cdc08d4`。§2.1 / PDF第39页说明stage1+S2bypass在M=0时采用默认属性而非页表结果；§14.5.30 / 第272–276页定义SCTLR及M位。特别注意照片`a9f00e0`只有七位十六进制，补齐是**0x0a9f00e0**：NSCFG0、WACFG2、RACFG2、SHCFG2、MTCFG1、MemAttr15，相关高位是标准属性字段，不能仅因简化Linux头文件未列全而认为读数异常。§14.5.40 / 第291页定义TCR2位6/5为TBI1/TBI0，0x60正是两位置1，非保留位。位解码经离线assert核对。

**结论边界**：按标准配置，该SMMU上下文不进行页表地址重映射，当前无需遍历两个零页表根；这不是全SoC的CPU/DMA地址域认证，也不证明旧描述符可复用、新DMA区域可达或读盘成功。§3.7.2 / 第86页还指出M=0时仍可能有地址大小检查；下游总线/权限也未验证。本轮只读取已列MMIO，未读页表RAM或旧描述符、未接管控制器、未响doorbell，苹果用户态和iOS界面仍未启动。独立只读判图与主要位解码一致，完整架构条文及高位解释由主会话核实。

后续首个RAM实验只考虑实时旧UTRL首32字节，不跟随UCD/PRDT指针、不写旧列表：必须先闭合地址域及映射/缓存属性证据，重读并前后核对唯一SID路由、CBAR/SCTLR、实时列表地址、HCE/HCS/RSR与两个doorbell；任一不匹配/活动/映射失败即拒绝。候选地址的完整CPU映射粒度必须在已核准普通非安全RAM内，排除XNU工作区、保留区与MMIO；本轮照片候选连同保守16KiB窗口处于原固件DXE Heap `[0xf8000000,0xffc00000)`、DT普通RAM `[0xf4600000,0x100000000)` 内，仅是离线范围检查，**没有据此读取RAM**。现有native UFS驱动的直接PA假设、旧slot安全和超时恢复风险仍未解决，不能原样启用。

当前手机已回Android；原v1/v1b及更早记录全部保留，所有运行profile均已消耗。此轮只保存照片、核实架构与同步记录，没有再运行新实验。

### 无人值守推进：32字节快照已返回；旧READ编码验证未返回（2026-11-03）

用户明确目标为连续推进至**真实iOS用户态**，不再要求现场盯屏/拍照。当前停留点是安全阻塞，不是把诊断当作最终交付。新增mode6/7均无hold、无存储命令、无SMMU/旧RAM写入；每项独立profile仅运行一次，原记录保留。

实际BSD新增`thor_ufs_snapshot()`和`thor_ufs_old_list()`：按实时UTRLBA计算，不硬编码照片地址；重扫SID、检查唯一非扩展匹配、原生ID1及已审计CBAR/CBA2R/SCTLR/TCR/TTBR、HCE/HCS/RSR、IE=0与两个doorbell=0，拒绝fatal状态。完整16KiB CPU映射必须落在原固件非安全WB DXE Heap `[F8000000,FFC00000)`；已实际遍历缓存DT所有固定reg保留区，零相交，且该范围不在当前Mu free heap `[AC000000,AE000000)`或XNU `[AE000000,B8000000)`分配池。入口要求MMU/D-cache关闭。用既有`io_map(..., VM_WIMG_DEFAULT, VM_PROT_READ, false)`建立Normal只读视图，避免Device/WB混用；两遍8个volatile 32位读取间使用`OSSynchronizeIO()`（DSB SY），前后比较完整相关快照。映射不是“失败必返回NULL”的保证，仍可能panic或硬件fault；稳定也不证明freshness/原子性或旧DMA目标所有权。

mode6专属验收是完整行`THOR UFS: old-utrd32 stable read-only\n`，不再以`cap=`放行。`thor-utrd32-v1`内核14,817,720字节/SHA-256 `a5d7f96f519c67239d52a92f951e83c61d5eb0a480165435f857804c6fbeb531`，镜像16,793,600字节/SHA-256 `86114799724d5b5188bbd02c057128a87d1b081474e8eb1c1b1acddd556154d7`。真机前检100%/31.7°C，14.094秒临时启动接受、30.454秒ADB恢复、45.438秒Android完成启动，仍_a。固定镜像成功分支支持稳定CPU只读快照已完成，但**没有导出原始marker或UTRD字节**，不把Fastboot OKAY或普通Android返回独立当证明；入口shim与前次已验证镜像逐字节不变。零内容允许表示“可访问快照”，不表示有效描述符或可重放。

mode7额外仅按UTRD中已对齐/受界限保护的UCD地址，读取首32字节UPIU。CT支持旧SCSI0/UFStorage1、DD=2、遗留OCS低字节=0；UCD须128对齐、完整16KiB范围仍在已审计Heap，同页复用映射。UCD双读后再读UTRD及全部MMIO/SID，拒绝指针/数据/状态变化；UPIU只接受普通LUN<8、SCSI命令集、基础头无EHS或数据段、R有W无、READ10/16、非零大端块数与期望字节数，长度比值为512..65536的2幂，不假定真实块大小4096。未检查或跟随PRDT，不发命令。专属验收完整行为`THOR UFS: old-read-command stable read-only\n`；旧mode6 marker不能放行。该scope仅观察编码，不证明已执行/可重放/PRDT目标安全。

`thor-oldread-v1`内核14,817,720字节/SHA-256 `ddabc236b2074e4835e0a0fd8d6cce846a346561487ef8a9c8078e7526aa3dcb`，镜像16,793,600字节/SHA-256 `18ec6954057abcaab2d5d126e114eff6dfbfb942918f11fd7351cbb0553da7d1`。前检100%/32.3°C，14.031秒接受临时启动；150秒内没有完成Android启动，165.094秒记录`no_completed_android_boot_within_150_seconds`。事后ADB/Fastboot均无设备，已停止所有真机测试，**没有重跑**。无原始日志，无法区分校验主动拒绝、RAM读取fault、返回失败或更早阶段；不推断UFS掉电、不声称读命令验证通过。需要用户长按电源恢复Android后才可继续测试，无需拍照。该profile已消耗。

离线实际代码测试先扩展59、再92场景通过，覆盖只读映射flags/prot、全部数组无写入、边界/高地址/映射失败、控制状态/数据/指针竞态、READ10/16与WRITE/EHS/长度拒绝、同页映射复用。17项msgbuf日志、handoff/payload、4项布局、早期返回及整补丁反向apply检查通过；各阶段4份manifest、实际kernel/命令、5份header一致，打包shim保持不变。独立只读复核`openai-codex/gpt-6.1-sol`未发现该范围实质阻断；其曾观察到构建前header尚未同步，打包时已同步并逐字节核准。模拟不代表真机数据新鲜性或读盘成功。

并行纯RAM装载实测：原`system.apfs` 2,476,716,032字节，SHA-256 `c28cca0867c0839c36128686c328a1c4654d01648aed1120320be42d049aefe5`；xz低内存/2线程后仍2,357,658,220字节，SHA-256 `607c388606c572eb5f7708277d1a946d2aafa8d8ae4f29efeca1bbd417fa2a83`，原卷及解压流哈希相同。仍超过现有payload/内嵌根/内核窗口及Fastboot 805,306,368字节上限，不能靠提高压缩率直接绕过存储通道。结果在`/home/thorbuild/thor-system-fit-v1/{RESULTS.md,measurement.txt}`，未装依赖或改原卷。高地址大RAM的所有权和分块上传通道仍未闭合。

无人值守日志另外只读审计了ramoops pmsg：按上游5.10可定位A7200000..A7400000及12字节DBGC header，但该范围与原厂FD跨阶段复用，当前Mu未映射，复位后保留/厂商内核行为未核实；**没有写入或启用**。不能为取得日志而盲写、关MMU或削弱验收。这一阶段发现原生`hc_put_back()`及loader接管有超时后换表风险，当时未改动/启用；后续修复与测试见下节。本轮无TUR、READ或其他存储提交。

该阶段源码/LocalPayload为mode7 checkpoint56，无hold、无原生UFS驱动启用；mode7未返回后用户已恢复Android。最新mode8/9进度及设备状态见下节。结构化证据`wsl-setup/thor-headless-storage-evidence.json`；日志`kernel-utrd32-build.log`、`thor-{utrd32,oldread}-v1-{build,regression,phone-test}.json/log`（具体文件保留）。目标仍未完成：苹果launchd/真实iOS用户态及界面均未运行；系统卷未写入手机，写分区前仍需单独明确确认。

### 恢复安全修复、停止边界通过、链路重启未通过（2026-11-03）

用户已在mode7失败后明确恢复Android并继续，主机核实ADB、`sys.boot_completed=1`、槽位_a，pstore为空。没有复用或重跑旧profile。离线复现并修复两个确定软件问题：原生`hc_put_back()`和loader `hc_take_back()`原先在DBR未清/RSR停止超时后仍换回旧表；修后必须确认自有基址/HCE/TMDBR、DBR=0及RSR停止，才ACK自有完成位或写回基址。恢复失败锁存后不再重试、不自动改认未知新基址为旧UEFI列表；native上层读取fallback/写入/flush传播错误，loader survey、block service、BlockIO2及再次装载均受门禁；USB下载/ramdisk/run/selftest/hang也拒绝，避免覆盖尚未确认停止DMA使用的内存。`tools/test-ufs-restore.py`先从HEAD复现旧缺陷，再编译真实恢复函数22种场景及真实上层fallback用例通过；部分入口/USB门禁为静态断言，完整switch-in时序不是全动态覆盖。当前专用loader已包含这些修复，但**native UFS驱动仍关闭，完整驱动集成未上机验证**。

新增mode8：沿本地EDK2 `UfsControllerStop()`实际代码顺序，仅向UTMRLRSR=0x80、UTRLRSR=0x60、HCE=0x34写0，每步先核两类doorbell为空、最多100×1ms确认，最后要求HCE=0、两RSR停止、两doorbell=0。保留mode6原生/SMMU/idle前置门禁，在任何旧RAM映射前返回；不改BA、不启动队列、不响doorbell、不发UIC或存储请求。专属完整marker `THOR UFS: stopped reset-state no-submission\n`，不能由旧cap或快照marker放行。

`thor-stopreset-v1`：镜像16,793,600字节，SHA-256 `ece49481c531a9b82fbab8438dc90cb4181c195aee5626dbc20c6f4723f357b1`；内核14,817,752字节，SHA-256 `4b9299fbb3bb02b0895cd91e51785c71dccee97b922a3132b54786afb0a248eb`。前检100%/31.8°C，14.281秒临时启动接受，30.688秒ADB恢复、45.719秒Android完成启动，仍_a。按固定专属成功分支，支持停止寄存器确认完成；**不证明总线DMA排空或内部缓存全失效**。原始marker未直接导出，不能把Fastboot OKAY独立当证明。

新增mode9：先执行已验证停止步骤，HCE=1后至少等1ms（Linux驱动依据，不称规范强制时限），再最多100ms轮询HCE与UICready；确认IE=0、两队列/两doorbell仍0、无fatal状态，只W1C清UIC完成bit10并读回确认，再ARG1/2/3=0、单次UICCMD=0x16 DME_LINKSTARTUP。成功要求新的UIC完成、ARG2低8位=0、DP/UCRDY、HCE/IE/队列/错误状态符合门禁；开启后的失败均转最终停止步骤，只有链路及最终停止同时通过才输出`THOR UFS: link restarted stopped no-dma\n`。没有DMA队列/BA/doorbell、PHY/clock/ICE、NOP/TUR或磁盘读写；不调用旧固件存储。Qualcomm平台hook可能影响本机能否启动，未据此盲写相关寄存器。100ms只是实验截止时间，不是充分等待的硬件保证。

`thor-linkreset-v1`：镜像16,793,600字节，SHA-256 `737b06a7fbf388d6fdd84b3e983a0d1ee8e45b4e609703fbb64c5cb30a28b7db`；内核14,817,784字节，SHA-256 `5e0e868965d8a741fd977544410bb348e46ea3498fff4fd6ef724049da847f10`。前检100%/32.2°C，14.000秒临时启动接受，**150秒内没有完成Android启动**，164.875秒记录`no_completed_android_boot_within_150_seconds`。事后ADB/Fastboot均无设备，已停止自动测试，未重跑。无原始内核日志，不能区分前置门禁、HCE重启、UIC/链路、最终停止或返回阶段；不声称PHY/供电故障，更不声称链路或读盘已通过。需要用户恢复Android才能继续真机。

实际BSD离线测试扩展至115项，含停止顺序、各阶段超时、HCE立即回显后撤回、旧UIC完成未清、UIC错误/无DP、重新出现活动队列及清理失败；只允许审计的寄存器写值，不允许BA或doorbell写。17项msgbuf、4项布局、payload、早期返回、恢复函数及整补丁反向apply通过；每版4份manifest、真实kernel/命令、5份header及既有入口shim逐字节核验。独立只读复核确认当前无DMA实验范围未发现阻断，未独立执行硬件或完整测试。当前源码/LocalPayload为mode9、checkpoint56、无hold；mode8/9均已消耗。

### 最小真实Apple用户态根研究：提取物未能认证可运行（2026-11-03）

并行分析原始Apple `launchd` 525,088字节、`dyld` 922,912字节、`vm_stat` 52,528字节；launchd或仅依赖libSystem的vm_stat仍需36库必需闭包，唯一缺失`libobjc-env.dylib`为弱依赖。实际iOS平台dyld-1066.8二进制和匹配开源代码都有`DYLD_SHARED_REGION=avoid`及disk-loader分支，**不是已在thor运行的证明**。先前8.72/9.20MB只是去除共享区后的尺寸账本，不是可运行根预计大小，不能删掉全局ObjC/LINKEDIT或绑定信息来硬凑。

已按用户既有构建依赖授权，在WSL独立目录解包官方`blacktop/ipsw` v3.1.741（仅CLI，不装服务或系统包），发布归档SHA-256 `992a93c708861c14118ebd69c3493d2f5d0af08f57fb345839630ece3e227b20`与GitHub发布asset digest相同；工具BuildCommit=`126b1d5ec810a3a7a94a9d4942aaa76ca03fb350`。从已校验IPSW单提OS cryptex内真实symbols文件，用已有unzbm解压；隔离cache-view，原43份cache及完整系统卷不改。提取libSystem约68KB成功，但36库批次在libcorecrypto报`failed to remap offset 0xa80`；libobjc输出86,510,912字节。实际输出保留cache虚拟地址且部分DATA段未页对齐，没有恢复完整独立bind/rebase契约；ipsw和DyldExtractor明确面向反汇编，Apple extractor亦清除部分fixup信息，**不能把导出成功当成可加载独立dylib**。未将任何导出库打包或上机，真实Apple用户态仍未运行。

分析与证据在`/home/thorbuild/thor-minimal-userland-v1/`（`closure-required.txt`、`closure-graph.json`、`source-hashes.json`、`dyld-avoid-evidence.txt`、`FOLLOWUP.md`、`REBUILD-ASSESSMENT.md`）；实测输出`/home/thorbuild/thor-minimal-extract-v1/`；摘要`wsl-setup/thor-minimal-userland-evidence.json`。可运行独立库重建或完整稀疏cache页依赖后端仍未闭合，不盲扩大RAM窗口。IMEM直写Fastboot也未启用：本机ABL实际已追踪路径读取PMIC原因，未证明IMEM magic的转换与优先级；仍未写PMIC/IMEM/ramoops。

mode8/9阶段真机记录为`wsl-setup/thor-{stopreset,linkreset}-v1-phone-test.json`；构建/回归日志同profile对应`.log`。全部原记录保留，后续状态见下节。

### HCE独立启停、PHY读取通过；带PHY前提及5秒等待的链路实验未返回（2026-11-03）

用户明确恢复Android后，主机只读确认ADB、`sys.boot_completed=1`、槽位_a、bootreason=bootloader，pstore为空。未重跑已消耗的mode9；后续三版各用新profile、固定哈希且只临时启动一次，不要求拍照。

| profile / 模式 | 独立范围 | 真机结果 |
| --- | --- | --- |
| `thor-hcecycle-v1` / 10 | 停止→HCE启用→至少1ms稳定等待及就绪检查→最终停止；不写UIC状态/参数/命令 | 14.015秒boot接受，30.359秒ADB恢复，45.265秒Android完成，_a |
| `thor-phycheck-v1` / 11 | 同一启用路径，另等100ms后单次DME_GET读取lane0 MPHY_TX_FSM_STATE，要求HIBERN8=1；最终停止 | 14.109秒boot接受，30.468秒ADB恢复，45.593秒Android完成，_a |
| `thor-linkphy-v1` / 12 | 先通过同一PHY检查，再清除旧完成位，单次LINK_STARTUP，最多5000次1ms完成轮询；最终停止 | 13.953秒boot接受，164.828秒记录150秒窗口未完成Android启动；事后ADB/Fastboot均为空 |

三版镜像均16,793,600字节。mode10镜像SHA-256 `1eb873c70c517d8309785b429f281f83016160ce812f6f58f2b8a8efa33fd74b`，内核14,817,784字节、SHA-256 `9538c41a857df0f4fa1c2abebc3c8188632de38f93b1f154b99f5f94090f1373`。mode11镜像 `4db7b2396725d8ec5c3f4666f056aa6e33bb78c4fc902bf9f0a5700baf69b3ed`，内核14,817,784字节、`9c4ccf8a452e38d77360102e7060b1a4e02b3e00d8f5a289b693708d18bd7c26`。mode12镜像 `a304a98e6148aee24e1f4540301b49b1f5f797d81ca028bcd1e24b97210af6b3`，内核14,817,888字节、`d394caea4b7bc3b3500ebce999dd024208c612a19e8de8c752b1f1ca0319816e`。各自原始输入和产物保留，不覆盖旧版。

PHY依据为固定参考`LineageOS/android_kernel_xiaomi_sm8450@992742f9cdcc5ba27e07464a5b2c6a8474ffd1f0`的`ufs-qcom.{c,h}`、`ufshci.h`：属性0x41、TX lane0 selector0、ARG1=0x00410000、DME_GET=0x01、HIBERN8值**1而不是8**。本实验是100ms稳定等待后的**单次GET**，不是Linux最多100ms重复GET的状态轮询。该参考`ufshcd.c`的UIC_CMD_TIMEOUT为5000ms，故mode12采用更充分且有界的等待；不是当前Android内核逐字匹配认证。不能把旧mode9的100ms截止当充分硬件保证，但新mode12也未返回，仍不能定位任一次实际失败阶段或认定仅由超时导致。

`thor_ufs_uic()`共用严格的完成清零、参数和提交前HCE/IE/UCRDY/队列/doorbell/fatal/UCCS复读门禁；每个命令都要求新完成及ARG2低8位成功。GET不要求DP，LINK还须DP；GET失败不发LINK。无命令重试。只有全部目标检查和最终停止成功才输出各自专属marker：mode10 `THOR UFS: hce reenabled stopped no-uic\n`，mode11 `THOR UFS: phy hibern8 confirmed stopped no-dma\n`，mode12 `THOR UFS: phy-checked link restarted stopped no-dma\n`。旧cap、HCE-only、PHY-only或旧link marker不能放行mode12。早期日志范围/panic拒绝与恢复失败锁存保留。

**证据边界**：两次正常返回结合固定镜像/实际payload/成功路径，支持HCE独立启停及PHY读取条件通过；没有直接导出marker或寄存器值，runner `bds_execution_proven`和manifest保守字段不改。mode12未返回，不能断言其GET、LINK、最后停止或返回的实际停点，也不能声称链路、DMA或读盘成功。当前实验均不映射旧UTRD/UCD RAM，不改BA/doorbell，不提交DMA、NOP、TUR或SCSI请求，不写SMMU、PHY、时钟、ICE、PMIC、IMEM、ramoops或手机分区。

当前BSD代码模型180场景通过（包括GET失败禁止LINK、两次独立新完成、5000ms截止前后、前置窗口变化、最终停止失败），另17项msgbuf、22项实际恢复模型及调用者门禁、4项handoff布局、payload/早期返回与整补丁反向apply通过。每版4份manifest、5份header、真实kernel/命令及不变入口shim已核验。当前源码/LocalPayload为`cpus=1 rd=md0 ufsprobe=12`、checkpoint56、无hold，Windows/Linux及生成输入一致；native UFS驱动仍禁用。日志`wsl-setup/thor-{hcecycle,phycheck,linkphy}-v1-{build,regression}.log`和对应`*-phone-test.json`；结构化摘要`thor-headless-storage-evidence.json`已同步。

**该轮测试后已停止真机，三版profile均已消耗，不复用。其后用户表示已重启并要求暂停；本次未复核设备，不继续测试或再次要求恢复。** 离线后续应核实Qualcomm PRE_LINK的timer、RX linecfg、VS_CORE_CLK_CTRL、clock gating、ICE检查及LCC配置，不能把HIBERN8单项通过当完整平台hook移植；未据参考机参数盲写。复用仍已初始化的原生链路也是待审计候选，不是已可提交NOP：必须先证明新队列内存所有权、DMA地址/缓存一致性和超时停止安全。系统卷仍在电脑，真实Apple用户态及iOS界面均未启动；写系统卷到手机分区仍须另行明确确认。

## 未完成及下一阶段

1. **构建环境**：XNU 与通用 loader 的 Linux 构建环境已验证，不再等待电脑重启。Mu-Silicium 的依赖、隔离 Python 环境和最小 thor UEFI 构建现已完成；完整平台驱动移植未完成；不关闭安全防护，也不自动重启电脑。
2. **thor UEFI**：最小无厂商驱动诊断包已通过 13 项架构协议正反检查和 BDS 定时事件实验；本机驱动 INF 目录仍不是已验证的整机组合。显示、USB、UFS 等后续仍需逐项适配，不能直接使用 pong 的驱动和内存图。
3. **最小引导测试**：独立 thor loader 与受限载荷已通过；XNU已通过VM、线程切换、IRQ、lockdown、BSD、mockfs RAM根及EL0 PID1的短时启动和正常定时返回。仍是短时诊断，不是完整 OS；失败且 USB 消失时无法自动恢复，没有恢复前不得自动循环重试。
4. **XNU**：已验证启动路径、首次内核线程切换、RAM根、EL0进程及单次计时唤醒/正常定时返回；持续抢占和压力未验证。触摸、GPU、热管理、充电等逐项移植，未验证前不启用。
5. **完整系统**：官方 iOS 16.5 IPSW 已下载并构建出本机测试系统卷，但尚未启动苹果用户空间。本阶段没有验证桌面、应用、联网、音频或相机；即使后续能启动，Apple ID/App Store 也不是项目支持目标。

当前最小里程碑是“本机引导及日志可复现”，不是刷入完整 iOS。

## 证据链接

- https://github.com/MrMoxing/ios-alioth
- https://github.com/oosexgang/hakios-xnu-kernel
- https://github.com/Project-Silicium/Mu-Silicium/blob/main/Silicon/Qualcomm/PalimaPkg/PalimaPkg.dsc.inc
- https://github.com/Project-Silicium/Mu-Silicium/blob/main/Platforms/Nothing/pongPkg/Library/MemoryMapLib/MemoryMapLib.c
- https://github.com/Project-Silicium/Mu-Silicium/blob/main/Building.md

只读独立研究使用模型 `openai-codex/gpt-6.1-sol`，核对了芯片级引导参考及参考仓库的 GIC 假设；没有进行硬件运行验证。
