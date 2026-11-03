# PmicDxeLa：thor / pong 静态初始化与等待分析

## 结论 / 优先下一测

设备证据将无进展区间收窄到 #33 PmicDxeLa，但 Mu vtimer 仍运行意味着这是 DXE 主执行流不返回，不是所有 CPU 执行都停止。静态文件尚不能确定正在等待哪一个条件，也不能排除初始化期间分派的异步回调。

建议先给下表调用点加前/后 breadcrumb 或使用已有复位探针分段，而不是先取消 PMIC 等待条件：

1. `0x15F0 -> 0x15F4`：DAL 模块环境初始化。
2. `0x1F264 -> 0x1F268`：**原厂 `InitRecursiveLock("SpmiBus", ...)`**。这是早期主路径，甚至在 PMIC SID 探测之前。
3. `0x135C4 -> 0x135C8`：PMIC 外设 resource manager 初始化。
4. `0x135D4 -> 0x135D8`：RPMh 句柄；`0x135D8 -> 0x135DC`：PAM/NPA。
5. `0x1628 -> 0x162C`：PON/按键消抖等待。
6. `0x163C -> 0x1640`：**thor 后段板级流程**，含 RTC 条件关机、电池/充电、I2C 及额外 SID3 写入。
7. `0x16A0 -> 0x16A4`：ADC DAL attach/init 和协议发布。

若只做一项字节级隔离，且已确认到达 `0x163C`，优先单独跳过这个后段调用。它移除若干硬件写操作，而不新增 PMIC 写入。若尚不知道是否到达驱动主体，先用 `0x15D0` 返回 EFI_UNSUPPORTED 的对照组，区分构造函数与主体。

所有建议均仅供短时 RAM 诊断，并保留 #34 立即复位；**不是正常充电/电源管理方案**。本轮没有应用任何补丁。

## 输入与地址

- thor：`Binaries/thor/QcomPkg/Drivers/PmicDxe/PmicDxeLa.efi`
  - SHA-256 `583fe8bfc947cd745e7e54b64de5bbd96cd2d7dc5095a2b6f15a917455615267`
- pong：`Binaries/pong/QcomPkg/Drivers/PmicDxe/PmicDxeLa.efi`
  - SHA-256 `cfe374f27bfa0c78d852ddcc1d1bec5b2b6017127b012be80a2d0242817a6474`
- 两者大小 204800 / 0x32000，PE32+ AArch64，ImageBase=0，入口 RVA=0x1000。
- `.text` raw/RVA=0x1000，大小 0x2A000；`.data` raw/RVA=0x2B000，大小 0x6000。
- **本文地址为 RVA，本次这些节恰好文件偏移=RVA；运行地址=实际加载基址+RVA。**

完整反汇编：`thor-PmicDxeLa.disasm.txt`、`pong-PmicDxeLa.disasm.txt`。

## 1. 入口实际调用顺序

```text
1000  /GS cookie wrapper
1150  DXE 模块 wrapper
1194  BL 1238，运行全部库构造函数
120C  BL 150C -> B 15D0，进入驱动主体

15D0  主体开始
15F0  BL 79B8，DALSYS module environment init
15F4  BL 134A4，核心 PMIC 初始化
  134B4 -> 13654
    13660 -> 8220：SPMI 通信初始化
      8238 -> 1B564：Locate SPMI protocol
      827C -> 1F150：本地 SpmiBus 环境映射和锁创建
        1F264 -> 6E14：InitRecursiveLock("SpmiBus", output=2DD90)
    13668 -> 7D08：扫描 PMIC/bus/SID、读取型号版本
  13540 -> 13948(6)：部分 ChipInfo family 的 PON/目标配置
  135B8 -> 12118：DAL property handle "/pmic/target"
  135C0 -> 12D2C：构建各 PMIC/SID 通信信息
  135C4 -> 24770：PMIC peripheral resource manager（不是 ADC 发布）
  135D4 -> 17608：RPMh create handle，名字 "pmic"
  135D8 -> 15370：PAM/PRM NPA resource/client setup
1608  BL 16D4：InstallMultipleProtocolInterfaces，一组 PMIC 协议
1618  BL 12E9C：发布另一组 PMIC 协议
1628  BL 1A0C0(2)：PON/key-debounce/计数等待
1630  BL 151C：注册两个事件通知，回调入口 1518 -> 3EB4
163C  BL 12F08：后段板级初始化
16A0  BL 4010：ADC init / protocol publication
16D0  返回，W21 非零转 EFI_DEVICE_ERROR
```

注意：上述硬件成功路径存在条件分支。若检测失败会先走 `PmicDxe: PMIC was not detected` 分支；不能把每个调用都当成必经。

构造函数共 11 个主要调用：6928、6968、69F8、6ADC、6C3C、6C40、6F38、7084、715C、7250、7828。

- 6F38：EFI_KERNEL_PROTOCOL / scheduler HOB 获取。
- 7250：ArmArchTimerLib 构造；频率零会 ASSERT（line 76）并停在 72B8。已知设备 CNTFRQ=19.2 MHz，不优先考虑此条件。
- 7828：DTBExtn protocol 获取；失败打印 `Locate DTBExtnProtocol failed: %r`，保存 NULL，但该构造函数自身仍返回 SUCCESS。后续使用不能仅依据“构造函数成功”判断协议存在。

## 2. 等待与永久不返回点

### A. 原厂锁 / 外部协议：优先检查

| 地址/流程 | 实际行为 | 判断边界 |
|---|---|---|
| 15F0 -> 79B8 -> 外部 DAL init | 对 DAL 全局函数表进行调用 | 此二进制不能证明外部实现一定无阻塞 |
| 1F264 -> 6E14 | `kernel+0x58 -> LockIntf+0x08`，InitRecursiveLock；锁名 `SpmiBus` | 明确早期初始化可调用原厂内核；超时/争用在原厂实现，不由 Mu vtimer 自动解决 |
| 6ED0 / 6F04 | `LockIntf+0x18/+0x20` AcquireLock/ReleaseLock | 本地 SpmiBus 交易和 DAL 同步包装使用；锁竞争可以进入原厂调度器 |
| 6DA0 | `kernel+0x28 -> MutexIntf+0x10` MutexAcquire | 存在原厂 mutex 路径；并非 IRQ 开着就一定能返回 |
| 1B5D0、1B62C、1B684 | 外部 SPMI protocol 的读、写、读改写 | 外部 SPMI 实现的等待/事件不在这两份 PMIC 文件内；不能据本地循环有超时就证明外部调用也有超时 |
| 17624 -> 1B9E4 -> protocol+0x30 | RPMh create handle | 返回 NULL 后打印 `Unable to obtain rpmh handle`，ASSERT `pm_rpmh.c:65`，停 1767C；外部函数若不返回亦可挂住 |
| 15370 / 156B0 等 | NPA/PAM 注册、资源/客户端创建 | 有协议间接调用及资源回调，不能把所有下游阻塞闭合到本 EFI |

已核对 EFIKernelInterface.h：本镜像的内核调用包装明确含 Mutex、Lock；缓存 Thread/Event 接口指针，但没有在已辨认的 PMIC 包装中找到直接 `EventWait` / `EventWaitTimeout` / `ThreadSleep` 调用。**不能把普通 delay 自动命名为 ThreadSleep。** DAL、SPMI、RPMh/NPA 外部实现内部仍可能使用这些服务。

`0x72BC` 实际 delay 用 `CNTVCT_EL0` 忙等，不是原厂 ThreadSleep，也不依赖 UEFI CoreTimerTick 软件时间：

```asm
72F8  bl 2135C          ; -> 25F10 MRS CNTVCT_EL0
72FC  add x20,x0,x20    ; deadline
7300  cmp x0,x20
7304  b.hs 7310
7308  bl 2135C
730C  b 7300
```

若 counter 不推进或换算异常它可不返回；设备 Mu vtimer 正常使“counter 完全不走”假设优先级较低。

### B. 无固定总超时的硬件/充电条件等待

1. **18658..186E0，函数 1861C**：重复检查充电源/PMIC 电池相关状态，每轮 delay 50000 us；仅依赖状态改变/错误退出，未见固定最大轮数。调用条件包括环境类型判断；当前 `1364C` 是 `MOV W0,#2; RET`，183D4 内一条要求返回 1 的进入分支正常不会成立。不要将它直接认作 v15 必经卡点。
2. **196F0..197B8，函数 1958C**：PMIC 型号 0x32/0x3C 且电压低于配置阈值时进入电池恢复循环；反复读取电压、维护充电 watchdog，直到电压达标或充电状态退出。**未见固定总时长上限**。健康但无法达到阈值/错误 ADC/错误充电配置均可表现为长期不返回。
3. **190A8..191CC，函数 18FB8**：阈值电压、充电源存在等条件决定循环退出，含每轮延时/LED 和 watchdog 操作；不是简单固定次数轮询。函数 19BCC 会调用它，属于后段板级充电流程。
4. **1A2D4..1A330，函数 1A0C0**：PON/按键判断依据另一组计数器 1C484 的绝对 deadline。1C484 读取一对 MMIO 高低计数寄存器（不是直接 MRS CNTVCT）；若这组计数器停走且按键条件一直保持，循环可不结束。**Mu vtimer 正常不能排除此类独立计数器故障。**
5. **1C4A4..1C4B4**：高—低—高一致性读循环；没有软件重试上限，正常硬件应快速完成。

### C. 本地 SPMI：有真无界遍历，但不是默认入口交易路径

`2CDA8` 初始为 00，PMIC read/write 包装默认转向已加载的 SPMI protocol；不是立即使用本地交易实现。

- 82DC：mode=0 -> 82F0 -> 1B5D0 外部读。
- 83B0：mode=0 -> 83C4 -> 1B62C 外部写。
- 8440：mode=0 -> 8454 -> 1B684 外部读改写。
- 85CC 才将 mode 设为 1；其直接调用者 394C 来自一个发布的协议方法，不是主体顺序调用。异步回调/消费者调用尚不能静态排除。

本地实现：

```asm
1FD14  cbz w27,1FD9C
1FD18  mov w0,#1
1FD1C  sub w27,w27,#1
1FD20  bl 1FED4          ; -> 22AA8 -> 72BC 延时
1FD24  ldr w8,[x22,#0x14]
1FD28  cbz w8,1FD14
```

交易每段设置计数 1000，所以不能把这里称作无超时 SPMI transaction poll。

但 `1F944..1F964`、`1FAD8..1FAE8`、`1FAF8..1FB20` 在**内存中的 SPMI channel/linked-list 描述表**中遍历，没有迭代上限；表链错误/成环可永远遍历。它们不是“等待 PMIC READY 位变为 1”的 MMIO 轮询，位 10 是链表结束/描述状态的一部分。

### D. 明确有界，不应误报成无限等待

- 7D08：2 个 bus、SID/逻辑索引范围 0..13 的枚举；单次外部 SPMI 调用仍可能不返回。
- 135E0..135F0：14 次模型查询，不是无界。
- 15F00..15F3C：时钟 settle，计数以 25 递增到约 2000；失败后可 ASSERT 死循环，而不是无限 settle poll。
- 18B28..18B58：100 次、每次 5000 us 的状态等待，有计数边界。
- ADC conversion 24CD4：使用 BSP 的 read timeout/interval 累加，打印 `VAdc - conversion timed out`；正常正 interval 时有界。DT/BSP 产生零 interval 时需要另查，不能仅看到 timeout 字符串就保证正确。
- APSD 204C4：存在 `stalling for 200mS before re-checking`；这也是被发布的充电协议方法，不应仅因字符串存在就说是入口必经。
- PBS：25Bxx 是 PBS peripheral-driver 初始化并有断言；镜像含 `pm_pbs_ram_image_verify` 错误字符串，但本轮未建立入口必经的无界 PBS READY/ACK 轮询。读取/写入仍借助 SPMI。不可虚构 PBS 已定位为卡点。

### E. ASSERT 死循环同样能让 IRQ 继续运行

| 停留地址 | 可见文件/行或条件 |
|---|---|
| 15C0 | `Pmic.c:180`，注册事件返回错误 |
| 7B00 | `DALModEnv.c:116`，`gpDALSYSInitFncPtr` 缺失 |
| 8270 | `pm_comm_spmi_lite.c:66`，SPMI protocol 初始化失败 |
| 13638 | `pm_core_init.c:66`，目标配置返回 NULL |
| 1767C | `pm_rpmh.c:65`，RPMh handle 不可用 |
| 15578 / 155BC / 15600 | PAM 初始化/分配失败，`pm_prm_init.c` |
| 24C1C / 24C50 / 24C84 | `pm_resource_manager.c:121/139/145` |
| 72B8 | `ArmArchTimerLib.c:76`，零频率；现有设备证据不支持 |

还有大量参数/资源断言。完整导航表 `thor-PmicDxeLa.waits.md` 自动收集 235 个 ASSERT 调用，以及所有已解码条件回跳/自跳；pong 为 233 个。

**范围限制：** 反汇编 .text 还包含数据/字符串，纯扫描自跳表可能有数据误识别。直接 CFG 仅用于导航：不解析所有跳转表/协议回调，既可漏掉间接到达路径，也会包含运行时不成立的条件。比如 `pm_dt_parser.c:897` 的错误路径受 1364C 常量返回值约束，不能把全量表每一行当作当前可达卡点。不能宣称已证明所有外部协议有限时返回。

## 3. 其他协议、配置和硬件副作用

| 依赖 | 证据 / 作用 |
|---|---|
| SPMI | 1B564 Locate，GUID@2B118=`FA5F306B-F47D-4AC4-A47D-882F8204EC30`；入口早期必查，后续 register read/write |
| DALSys | 79B8 模块环境，7A78 获取函数表；/pmic/target、设备 attach、属性和同步 |
| DTBExtn | constructor 7828；DT nodes / parser/ADC BSP 需要其导出方法。不能假设主配置必来自 uefiplat.cfg |
| ChipInfo | DAL device ID 0x0200006F，调用表 +0x70 获取 family；型号分支/ADC BSP 选择 |
| PlatformInfo | DAL device ID 0x02000139；板类型决定是否进入部分充电初始化 |
| cmd_db | wrappers 1B7D8..，GUID@2B2B8=`1C34F691-D33D-4E14-B8F8-32C6C029E95B` |
| RPMh | 17608 / 1B9E4，GUID@2B2C8=`E1D0B573-F29F-495D-9352-CA0DD42A0A74` |
| NPA | wrappers 1BC54..，GUID@2B1F8；PAM resource/client 注册，不能将 2B2D8 的映射协议误认作 NPA |
| TLMM / I2C | 12F08 后半，GPIO7/11、电源/外接 I2C PMIC探测，打开 instance=6，I2C transfer 参数含 2500 |
| SCM | 发布/辅助路径 137xx 使用 SCM；#28 已加载并不保证所有 SCM 调用都会完成 |
| PmicGlink / GLink | 未找到直接 GLink/PmicGlink 接口导入或名字。未建立入口直接等待 GLink/AOP 回复的证据；RPMh/NPA 内部影响属于间接、未闭合部分 |
| SMEM | 没有识别出本模块直接请求的具体 SMEM item；不能编造一个 SMEM ID。DAL/DTBExtn 的下游实现可能使用共享内存 |

DT/属性键（已从镜像交叉引用）：

- `/pmic/target`；`/sw/pmic/pm/sw-config`、`/sw/pmic/pm/pon`、`/sw/pmic/pm/charger`、`/sw/pmic/pm/haptics`、`/sw/pmic/pm/display`、`/sw/pmic/pm/camera`。
- `/sw/pmic/arb/access`、`mgpi`、`pvc`，`driver-post-init`。
- PON：`pshold`、`reset-type`、`smpl-delay`、`s1-ms`、`s2-ms`、`s3-src`、`timer-value-ms`、UVLO/OVLO 和长按电源键消抖。
- 充电：`charger-pmic-index`、`skip-loader-dbc`、`skip-core-dbc`、`boot-wo-batt`、`float-voltage-mv`、`fast-charge-ma`、`icl-ma`、`usb-suspend`、`batt-detect-src`、`vbat-thd-rtc-pon`、`vsys-min-recover-mv`、`vflt-recover-mv`、`ibat-via-ext-sense`。
- 外部充电：`%s/bq25790`、`i2c_instance`。
- ADC：`pmic-sid`、`pmic-device`、`read-timeout-uS` 和 VADC BSP 名。

没有找到本模块直接使用 ASCII/UTF-16 `ChargerDxe`、`QcomChargerApp`、`DisableChargerApp` 等键的证据；thor ConfigurationMapLib 本身也没有这些条目。不能把关掉一个不存在的 uefiplat 键视作关闭 PMIC 驱动内的充电初始化；它与后面的 QcomChargerDxe 不是同一层。

### RAM 启动不等于不改硬件

12F08 的 thor 新增分支中，若 RTC PON 原因及计数差条件成立：

```asm
13058  mov w1,#0x6246
13060  mov w2,#0x80
13064  mov w3,wzr
13068  bl 83F0          ; SPMI masked write
13070  mov w1,#0x6248
13078  mov w2,#1
1307C  mov w3,#1
13080  bl 83F0
13088  bl 136B0         ; 关机请求
```

136B0 会先调用 6090，再通过 gRT->ResetSystem(Type=2) 请求 shutdown。电池缺失 185F0、恢复失败 19888、部分按键/充电分支也可到它。**不要为了“让启动继续”直接 patch 掉所有 136B0 调用或屏蔽全部电池安全检查。**

thor 在 13314 之后还有 SID3 0x2842/0x2844/0x2845、0x2946/0x2952 以及 SID0 0x7F48/0x7F4C 等写入。仅凭本二进制不能为每个地址保证电气语义，故不提供改变写值/SID 的补丁。

## 4. 与 pong 的实质对照

两者大量差异是函数/字符串移动，不能把完整二进制 diff 当成 pong 的兼容性补丁；README 没有列出 PMIC 补丁。

| 项目 | thor | pong | 判断 |
|---|---|---|---|
| 主体入口 | 15D0 | 15D0 | 骨架一致 |
| 核心初始化 | 134A4 | 1320C | 流程高度对应，不是 pong 跳过全 PMIC |
| 后段初始化调用 | 163C -> 12F08 | 163C -> 12F10 | 都保留；不应直接复制整段代码 |
| RTC PON 判断 | 12F34..1308C | pong 无对应开头逻辑 | **thor 新增**，涉及条件关机 |
| 外部 I2C 后处理 | 13314..1344C 额外 SID3/SID0 writes | 131B0 关闭 I2C后走返回 | **thor 新增实际硬件操作** |
| 初始化选 PON PMIC | ChipInfo family 0x84/0x8D，依次查索引8/model0x2E、2/model0x25、3/model0x32 | 相同顺序及常量 | 不是 thor 独有 PM8350B SID 错配证据 |
| PMIC 枚举 | 2 buses、索引范围0..13 | 相同结构 | 未证明实际设备每个型号/SID；不可将逻辑索引盲改成裸 SID |
| ADC BSP attach | 1CA24；最多4个 BSP 项；回退选择有所放宽 | 1CB58；最多3项；额外检查型号0x32/0x3C | 有行为差异，真实 BSP 值来自 DAL/DT，不在此报告中伪造 |
| 型号字符串 | 同含 PMK8350/PM8350/PM8350B BSP；额外 `/vadc/pm8150c` | 没有额外 pm8150c 字符串 | 额外字符串不等于它在入口必被使用 |
| WL2866 | 含8条专属诊断字符串 | 没有 | 本轮没有建立它们到入口的直接代码交叉引用，**不能据此认定在此卡住** |
| 电池读取 | 存在 ADC/PMIC读取路径 | 有额外 i2c_open/read失败字符串和电池状态日志 | 指向 OEM 电池读取实现差异；两者实际硬件/profile 不可互换 |

头文件可确认 PMK8350=0x2F，PM8350=0x30，PM8350B=0x32，PM8450=0x3A。代码还比较 0x3C，但当前提供头文件未定义该值，不擅自把它命名为 PM8450。没有 `pm8450` 字符串也不能证明通用探测不支持该器件。

没有静态依据认为把 pong 整个 PmicDxeLa 替换给 thor 是安全测试：真实充电器、ADC、电阻、电池阈值、SID 和 GPIO 不同可能导致硬件错误设置。

## 5. 最小字节诊断与风险

完整机器可读清单：`pmic-probes.json`，含输入 SHA、旧/新字节和 checkpoint。**一次只做一项。**

| 诊断 | 文件偏移 | 旧字节 -> 新字节 | 风险/用途 |
|---|---|---|---|
| 主体立即返回 EFI_UNSUPPORTED | 15D0，8字节 | FD 7B BD A9 F5 0B 00 F9 -> E0 0B 41 B2 C0 03 5F D6 | 保留构造函数，跳过所有主体硬件操作；PMIC/ADC协议缺失，仅判断#34能否复位 |
| 跳后段板级初始化 | 163C，4字节 | 33 46 00 94 -> 00 00 80 52 | BL 12F08 -> MOV W0,#0；移除该段 RTC/充电/I2C/SID3 writes。必须先确认到达，否则没有判别力 |
| 跳 PON/key等待 | 1628，4字节 | A6 62 00 94 -> 00 00 80 52 | BL 1A0C0 -> MOV W0,#0；取消某些按键消抖/条件关机策略，只在定位到此调用后试 |
| 跳 PAM/NPA 注册 | 135D8，4字节 | 66 07 00 94 -> 1F 20 03 D5 | BL 15370 -> NOP；后续 PMIC资源缺失，可能只是将失败后移，非修复 |

不推荐盲跳 135C4 的 resource manager 或 1F264 的锁创建：后续驱动数据/锁句柄可能未初始化，而不是安全地“保留现状”。不推荐改 SID、伪造电池存在/健康、取消温度保护，或清所有 PON/关机调用。

若在 RAM 中改指令，先核对加载模块和旧指令，并做 instruction-cache synchronization。记录日志优先用已分配 RAM breadcrumb，在普通执行流输出；不要从 timer IRQ 中递归 DEBUG，也不要在保存参数/栈不完整时插入 printf。不要把函数中间的 BL 直接改成 RET（会破坏当前栈帧）。

两个二进制 PE CheckSum 均为零；这些诊断不需要改 checksum。未生成补丁 EFI。

## 6. 摄像头可对照的信息

**不是每个阶段都有无条件进入日志**；以下字符串仅在对应条件触发时打印。没有输出不代表没有执行，也可能卡在打印本身。

| 字符串/断言 | 位置和含义 |
|---|---|
| `Locate DTBExtnProtocol failed: %r` | 7878，构造函数发现 DTBExtn 获取失败 |
| `Lockinit failed %r` | 6E78 后输出；若锁调用本身不返回，不会打印此句 |
| `Module cannot re-initialize DAL module environment` | 79E4，DAL 环境重复初始化 |
| `Locate protocol failed` / `Invalid SPMI protocol handle` | 1B598 / 1B5C8，早期 SPMI 查找 |
| `PMIC:  Initialization failed hProp_target handle retrieval!` | 12158 / 后续 DAL logging，/pmic/target 失败 |
| `Unable to obtain rpmh handle` | 17644 取字符串，随后 pm_rpmh.c:65 |
| `Failed to initialize PAM Client Layer !!!` | 15540；PAM/PRM缺少目标属性 |
| `PmicDxe: PMIC was not detected` | 1650，枚举结果不成功 |
| `pon_reason.rtc:%x rtc_rw:%x, rtc_alarm:%x` | 13014，**证明已进入 thor 新增 RTC 分支** |
| `*** Failed to open i2c instance. (i2c status : %d) ***` | 132D0，板级 I2C6 |
| `*** Failed to detect external I2C PMIC. PMIC is left at default state. (i2c status : %d) ***` | 132F4 |
| `dump 0x2950=0x%x, 0x2951=0x%x, 0x2952=0x%x, 0x2946=0x%x` | 13420，**后段 SID3 writes 之后** |
| `Battery ID: %dOhm` / `battery missing` / `No battery, Shutdown!` | 后段电池检测；最后一句后可请求关机 |
| `vbat:%d, vbat_thres:%d` | 190A0 设置格式串，充电门槛等待 |
| `first loop charging_ongoing: %d` | 190A4 设置格式串，充电流程第一轮 |
| `Charger:%s V%s:%dmV I%s:%dmA CHG_STS:%s` | 19414，充电监控 |
| `Pet Charger wdog failed` | 19568，充电看门狗维护 |
| `battery recover failed` / `Battery recovered` | 19868 / 1989C；前者后续有 shutdown 路径 |
| `Elapsed tick: 0x%x, Wait tick: 0x%x` | 1A3C4，按键/计数等待条件 |
| `PmicDxe: Unable to install ADC protocol handler` | 16B0，主体最后阶段 ADC 不成功 |

断言最有用的组合：`pm_comm_spmi_lite.c +66`、`pm_core_init.c +66`、`pm_rpmh.c +65`、`pm_resource_manager.c +121/139/145`、`Pmic.c +180`。

## 已验证 / 未完成

已对两份实际文件反汇编并核对 SHA、主入口、关键调用指令、局部等待边界及板级差异；生成静态导航索引、等待/ASSERT清单、拟议诊断清单。所有新文件在 `E:/IOS/thor-uefi-full/analysis/`。

未修改源码或原始厂商二进制，未生成补丁 EFI，未构建/刷机/操作手机。尚缺实际停留 PC / 前后 checkpoint / 摄像头最后一条断言；外部 DAL/SPMI/RPMh/NPA 的动态等待及实际 DT/BSP 值未闭合，因此没有宣称已经找到唯一根因或给出安全永久修复。
