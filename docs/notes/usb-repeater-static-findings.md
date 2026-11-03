# thor：USB repeater / 共享 I2C 静态诊断

## 结论先行

1. **`393280 = 0x60040` 是 `(reg << 16) | data`，即向 repeater 寄存器 `0x06` 写 `0x40` 失败，不是错误码。** 原日志把真正的 I2C 返回值覆盖了。建议第一轮只改一个打印参数，先取得真实状态。
2. 最早的 `usb_shared_i2c_write, not open ... : 0` 来自 **redriver 的另一份上下文**，不能据此说 repeater 没打开。后面的 `write failed reg|data` 反而说明 repeater 当次已有非 NULL I2C handle，并实际调用了传输。
3. UEFI 的共享 I2C 使用 **CPU FIFO + 软件轮询**；Android 的同一 SE5 总线配置为 shared + GPI DMA。固件已为 I2C 时，UEFI 会跳过一次初始化，其中包含 `DMA_MODE_EN=0`。**ABL 遗留 DMA/GSI 模式是值得检查的兼容性假设，不是已确认根因。**
4. UEFI 平台 8 的 repeater 表是 `06=40, 07=22, 08=63`；后两项与 thor Android DT 的 **host** 参数完全一致，而不是 **device** 参数 `07=00, 08=62`。但现在首项就失败，改后两项不能修复 I2C。
5. **`Attach/UFP`、`usb_phy_init_success`、`usb: started` 均不能证明 USB2 D+/D− 路径已连通。** 中继器供电/复位、模式、PHY 与 DWC3 事件通路仍需分别验证。当前约 10 秒复位未定位。

本报告没有构建、设备操作、修改源码/原始 EFI，也没有创建补丁 EFI。PmicDxe 检查仅限用户此次指定的 `i2c status 22` 日志来源，不重新研究已解决的 SPMI 中止问题。

## 1. 输入与证据范围

实际 USB 输入：

`Binaries/thor/QcomPkg/Drivers/UsbConfigDxe/UsbConfigDxe.patched.efi`

- 大小：106496 字节。
- SHA-256：`2c90173448c379e87da5b551701c3d9bb2ff51acdedd94db13479eb29233c3e6`。
- 本文涉及的文件偏移与 RVA 相等，已检查 PE 节映射；运行时地址须加实际镜像加载基址。
- Android 证据：`analysis/thor-stock.dts`。**Android DT 不是当前 XBL DT，不能据此声称已取得正在使用的 XBL 参数。**
- 辅助 I2CDxe：49152 字节，SHA-256 `3b2904198c63bfce5adc44d76d15b02dbe56d3a2ccfdd4ec96f8d68b869f4e80`。
- `EFIClock.h` 已读取，核对了协议表偏移；没有推断未读取的 thor DSC 绑定。

可复核文件：

- `usb-repeater-evidence.txt`：关键路径完整指令段、原始表、I2CDxe 对照及 PMIC 日志来源。
- `usb-repeater-probes.json`：三个**独立、未应用**实验的旧/新字节及完整输入/输出哈希；同时列出原 USB 和此前 EBS 补丁版本两种基线。
- `inspect_usb_repeater.py`：只读检查输入，仅生成上述文本/JSON；不生成 EFI。
- `thor-I2CDxe.repeater.disasm.txt`：辅助驱动反汇编。

## 2. 日志与 repeater 路径

### 2.1 最早的 not open 不是 repeater

```text
890C -> E448 -> E50C      usb_redriver_set_usb_mode，独立上下文 0x17F78
  E570 -> E44C           仅平台类型 0xB 真正打开该 redriver
  E490/E498              其他平台返回 1，但没有创建 handle
  E598..E5A8 -> E968     随后尝试表写入，遇到 NULL handle，打印 not open
891C -> E354 -> E6EC     才开始 usb_repeater_init，上下文 0x17FA8
```

redriver 的打开分支设置 slave `0x1C`，并非 repeater 的 `0x4F`。在平台 8 上，早期这条 not-open 日志有上述静态解释；不能将它当成 SE6/repeater 打开失败的直接证据。

### 2.2 平台日志 80000 的含义

`E23C` 获取平台信息，`E318..E33C` 使用 `type * 10000 OR version` 组合打印；`E224` 的格式串是 `%a: %d\n`，**十进制**。因此 `platform: : 80000` 与 `type=8, version=0` 相符，不应当直接解释为平台值 `0x80000`。

### 2.3 repeater 打开、调参、读回

```asm
E7C0  MOV W8,#6                  ; I2C API instance
E808  CMP W20,#8
E810..E828                       ; 平台8/0x22：表166B2、3项、slave 0x4F
E854  MOV W0,#6
E868  BL FEC4                    ; i2c_open(6, &handle)
E870  CBNZ W0,E888               ; 失败才打印 Failed open，含原始状态
E874  LDR X8,[X19,#0x20]
E878  CBZ X8,E888
E87C  MOV W0,#0
E880  BL E8AC                    ; 三项写入，然后 E624 读回
```

平台 8 表的原始内容：

```text
166B2: 06 40 07 22 08 63         ; reg,data 三组
```

写循环位于 `E928..E950`，每次 `E938 -> E968`。任一写返回 false，立即离开，**不再写后两项，也不执行末尾读回**。全部写完才 `E954 -> E624`。

`E624` 逐项读回并打印，但只检查读传输成功，**没有把读值与写表逐项比较**。其读回日志为 `reg*10000 + value`，不要和失败日志的 `reg<<16 | data` 混用。

`E6EC` 多个出口最终在 `E71C` 将返回值置零；上层 `891C` 也没有检查其返回值。故不能用入口打印的 `usb_repeater_init: 0` 判断初始化成功，调参失败也不会阻断后续启动。

### 2.4 0x60040 如何形成

```asm
E9A4  AND W19,W1,#0xFF           ; 寄存器号
E9C8  BL 10570                   ; 原始 I2C status 在 W0
E9CC  CBZ W0,EA08                ; 0 才是成功
E9D0  LDURB W1,[X29,#-4]         ; 覆盖 W1 为待写数据
E9D4  ADRP X0,0x16000            ; 此处也覆盖了原始 W0
E9D8  ADD X0,X0,#0x728
E9DC  BFI W1,W19,#16,#8          ; 拼成 reg|data
```

因此日志只能确定“`reg=06,data=40` 的 I2C 调用返回非零”，不能区分 NACK、软件超时、参数错误或其他失败。没有读取该芯片数据手册/驱动寄存器定义，**不能仅凭 06=40 就把它命名为 power-enable 或 D+ 上拉位**。

## 3. 共享 I2C：XBL 参数、时钟、FIFO 与错误

### 3.1 DTB 参数来源及限制

`10788` 查找 `/soc/i2c`，再格式化 `/soc/i2c/i2c_device_config_%d`。repeater 的 API instance 为 **6**，所以查找后缀 `_6`；Android 将硬件称为 **SE5**，两者不能直接视为冲突，也不能盲改成 API instance 5。

`2778` 定位 XBL DT 协议；`27E0..28F4` 转发节点/属性操作，协议缺失时返回 `-0x3F5`。`FCE4` 只是填入库上下文，**其返回零本身不证明真实 DTB 可访问**。

配置解析到的结构：

| 字段 | 结构偏移 | 读取/约束 |
|---|---:|---|
| core_base_addr | +00 | 指针宽度值；与 qupv3_instance 配对校验 |
| common_base_addr | +08 | 指针宽度值；同上 |
| core_offset | +10 | 不大于 0x100000 |
| qupv3_instance | +14 | 字节；仅 0/1/2 对应三组固定窗口 |
| core_index | +15 | 字节，用于实例匹配 |
| se_index | +16 | 字节，不能用 API instance 6 直接替代 |
| gpi_index | +17 | 字节；存在不等于实际走 GPI |
| core_irq | +18 | 32 位 |
| polled_mode | +1C | 32 位，非零走本报告的同步轮询完成路径 |
| scl_encoding / sda_encoding | +24 / +28 | TLMM GPIO 编码 |
| tcsr_reg_offset | +2C | 不大于 0x30000 |
| tcsr_base_addr | +30 | 解析器要求等于 0x01FC0000 |
| tcsr_reg_value | +38 | 32 位 |
| common clocks / se_clock | +40 / +48 | common_clocks 引用的 clocks 列表及 SE clock 名 |
| clock_config 数据表 | +50 | 包含 SE 时钟频率、bus_speed、分频与周期字段 |

`qupv3_instance=0` 时解析器要求 base/common 分别为 `0x00900000/0x009C0000`；另外两组为 `0x00A00000/0x00AC0000`、`0x00800000/0x008C0000`。**这只是二进制允许值，不是已读到的当前配置。**

`clock_config` 节点解析 `se_clock_frequency_khz, bus_speed_khz, clk_div, t_cycle, t_high, t_low`。二进制虽含 `min_data_length_for_dma` 字符串，但本段解析路径没有读取它；不能据该字符串断言 DMA 已实现。

repeater 已走到 `write failed`，意味着当次本地库至少已有可用 handle；若此 handle 是本次新建，则它此前已通过 DT 参数解析、HWIO/时钟/TLMM 等打开阶段。故“整个 XBL DT 不可访问”不能作为这条写失败的首选解释；**PHY 子节点/属性仍可单独缺失**。

### 3.2 open 的真实操作

```text
FEC4 -> 10788             获取 XBL 配置
10024 -> FD28            首次 core 初始化
FD94 -> 11BC0            中断注册包装：此实现直接返回1
FDB0 -> 1181C            HWIO 映射 base/common
FDC0 -> 11940            common_clocks 和 se_clock 组件使能
FDD0 -> 11A1C            TLMM SCL/SDA 配置
FDE0 -> 11610            GENI 硬件/FIFO 初始化
```

`11940` **并非没有开时钟**。`11FAC` 获取 Clock 协议，`12008` 调用协议 `+0xF8 GetID`；`12060` 先尝试 `+0x58 EnableClockPowerDomain`，失败再尝试 `+0x10 EnableClock`。这些偏移已与 `EFIClock.h` 核对。不能将 `+0x58` 错认成 IsClockOn，也不能声称提前开 SE 时钟必然修复问题。

此路径没有看到对 Clock 的 SetClockFreqHz 调用；传输函数另依照 `clock_config` 配 GENI 分频/时序，因而 **源时钟实际频率是否仍匹配 XBL 表**值得读回核对。

打开失败可包括参数/配置缺失、分配失败、HWIO 映射失败、Clock 组件打开失败、TLMM 失败、固件初始化失败；`FD28` 的映射/时钟/TLMM 返回码分别为 `0x24/0x20/0x21`。不能将所有非零状态称为超时。

### 3.3 没有证据支持直接“释放 TCSR 锁”

本地库确实读取并校验 `tcsr_base_addr/offset/value`，但是在已跟踪的 USB I2C 打开/传输/固件初始化路径中，**未看到按这三个字段写 `tcsr_base_addr + offset` 的操作**。不要把“DT 中有字段”当成“此路径执行了解锁”，也不能反向证明 TCSR 一定锁住。

固件加载会操作 **common_base + 0x118/0x120**，但它们不是上述 `0x01FC0000 + offset` 地址，不能混称为同一个 TCSR 锁。安全所有权/访问权限仍可能依赖 ABL/安全侧。

没有取得当前 `_6` 节点的真实 offset/value，故本报告**不给出臆造的 TCSR 解锁地址、magic value 或全局清零补丁**。

### 3.4 FIFO，而非 GPI/GSI 传输

`E968 -> 10570` 将一字节寄存器地址和一字节数据拼接成单个写 descriptor，flags=7；`10668 -> 10268 -> 11740 -> 11140` 提交 GENI 命令。CPU 直接写 TX FIFO，读操作直接取 RX FIFO，没有在这条路径提交 GPI DMA descriptor。

`11740` 在 polled_mode 非零时每次等待 5 微秒、调用 `113F0` 检查完成。预算常数为 `0x64000 = 409600` 微秒，**并不是 10 秒**；实际墙钟另含函数开销。状态未完成会返回 10。`E968` 设置的 W7=2500 不足以替代对实际库内等待逻辑的核查。

以 **有效 SE base 为 B**：

| 偏移 | 本路径操作/用途 |
|---:|---|
| +020 | FORCE_DEFAULT/恢复相关写入 |
| +048 | GENI 时钟选择/分频配置 |
| +258 | DMA_MODE_EN；固件完整加载路径写0 |
| +260/+264、+284/+288 | TX/RX packing 配置 |
| +26C/+270 | I2C TX/RX 长度 |
| +278/+27C | I2C SCL 时序配置 |
| +600/+604 | 主命令与 cancel/abort 控制 |
| +610/+614/+618 | 主中断 status/enable/clear |
| +644 | 从中断 enable 配置 |
| +700/+780 | CPU TX/RX FIFO |
| +804/+80C | RX/TX FIFO 状态 |
| +810/+814 | FIFO watermark |
| +E18/+E1C | GSI/SE 事件与中断路由控制，本地初始化清零 |
| +E24/+E28 | FIFO 硬件参数 |
| +1000/+1004 | GENI 固件版本/协议字段 |
| +1010 起 | 完整加载路径复制固件 RAM |

若运行时配置确认 B=Android 的 `0x00994000`，关键地址才可写作 `0x00994258/0x00994610/0x00994600/0x00994700/0x00994E18/0x00995000` 等；**先核对映射和访问权限，不能只因 DT 有地址就无保护读取**。

### 3.5 ABL 遗留 DMA 模式的具体静态依据

```asm
11C78..11C88  B = core_base_addr + core_offset
11C8C        LDR W8,[B+0x1000]
11C94        AND W8,W8,#0xFF00
11C98        CMP W8,#0x300        ; 已为 I2C 协议
11C9C        B.NE 11CA8
11CA0        MOV W0,#0
11CA4        B 11F04              ; 直接返回成功
...
11E24..11E28 STR WZR,[B+0x258]    ; 只在完整加载分支清 DMA_MODE_EN
```

`11610` 随后会配 FIFO watermark、清 `+E18/+E1C` 等，但本段没有无条件清 `+258`。因此 **协议正确不等于当前传输模式与 CPU FIFO 库一致**。要先读 `+1000、+258、+E18、+E1C、主状态/IRQ`，再决定是否做“idle 条件下只清 DMA_MODE_EN”的实验；不要直接强制重载整个 SE 固件。

另一个交接边界：`116C0` 读取 `polled_mode`，`116C4` 非零直接返回，跳过 `116C8..11710` 对 `+614/+644` 的 IRQ enable 配置。故不能声称轮询初始化把所有 IRQ 相关状态都重新建立了；若固件快速返回分支与轮询分支同时出现，应对比实际 enable/路由值。**目前未查明该版硬件的 IRQ status 是否受相应 enable 位影响，不能据此直接补写 IRQ mask。**

### 3.6 状态 22 与 PMIC 日志

USB 错误译码的硬证据：

```asm
11448  LDR  W23,[X21,#0x610]
1144C  TBNZ W23,#10,1147C
1147C  MOV  W22,#0x16             ; 十进制22
```

独立 I2CDxe 的 `3E10..3E80` 与 USB 的 `11448..114B8` **逐字节一致**，同样由 GENI 主中断 bit10 生成 22。按常见 GENI I2C 定义，这是 GP_IRQ1 / NACK 类；本仓库未提供该状态枚举/该版硬件定义，不能再声称一定是地址阶段还是数据阶段的 NACK。它不是 Linux `errno 22 = EINVAL`，也不是该轮询循环的软件超时 10。若得到真实 22，应优先核对 slave 地址、供电、reset、引脚及总线时序，而非直接延长软件等待。

只为解释用户指定日志，核对了 PMIC 的两条来源：

- `132B8 -> 2264C`：`i2c_open(6, &handle)`，经协议表 `+8` 转发。
- 打开成功后 `1348C -> 226E0`：读3字节，经协议表 `+0x18` 转发；`13494` 非零同样进入最终警告。
- `132F4..13308` 格式化的 status 是上述路径保留的原始 W20，并没有把 EFI_STATUS/errno 改成22。
- PMIC 查询的 I2C 协议 GUID 为 `B27AE8B1-3E10-4D07-AB5C-EB9A6DC6FA8F`，已在 I2CDxe 中定位。

**最终警告复用了 open 和 read 失败出口，单独这一条日志不能判定失败阶段。** USB 当前错误日志没保留 status，不能宣称它已经证实与 PMIC 同为22。Android 将 PM8008 与 repeater 放在同一 SE5 总线上，只能提高“共享依赖异常”的可疑程度，不等于 PM8008 失败导致 repeater 断电。

## 4. 无 I2C 调参能否工作？USB2 物理链路的前提

**条件上可能，当前证据不能保证。** 若芯片上电默认值可用于设备模式，且 ABL 保留的电源、复位释放及配置没有被破坏，它可能不需要重新调参。但当前没有芯片默认值/读回/波形证据；也不能把三个写入都称为可有可无的眼图调参。

Android thor DT 给出：

- `ssusb@a600000` 使用 eUSB2；子 DWC3 maximum-speed 为 high-speed。
- `hsphy@88e3000` 为 `qcom,usb-snps-eusb2-phy`，关联 `eusb2_repeater@4f`。
- repeater `vdd18` 指向 PM8350 S10（1.8V），`vdd3` 指向 PM8350 L2（DT 初始3.072V，允许2.7–3.3V）。
- SoC PHY 供电为 PM8350 L5 与 PM8350C L10；不能用 repeater 电源正常代替 PHY 电源检查。
- reset 为 **PM8350C GPIO7**；I2C SE5 的引脚为 **GPIO206/207、qup5、pull-up**。
- device overrides `<62 08 00 07>`，host overrides `<63 08 22 07>`，顺序为 value/address；与 UEFI 的 reg/data 顺序不同。

以下是“上拉能到达 PC”之前需要逐层满足的检查表，不声称都已在本次 USBConfig 镜像中追到最终驱动实现：

| 层级 | 必要条件与当前证据边界 |
|---|---|
| Type-C/VBUS | CC attach、UFP 角色、VBUS有效且控制器的 VBUS/session 逻辑看到它。Attach/UFP 日志不验证 D+/D−，也不替代 VBUS 实测/协议返回值。设备模式不得为了检测而开启 host VBUS source。 |
| repeater 电源 | 两路真实供电稳定；NPA vote/协议返回零不等于电压测量。不要因同总线 PM8008 警告就猜它供给这两路。 |
| reset | 释放正确 PMIC GPIO、正确复用和电平；`E358` 调 PMIC GPIO 表 `+8`，参数 `(2,6,0)`，等待200us，再 `(2,6,1)`。这是 API 参数，不能未经枚举核对就把6改成7；零基索引可能对应 GPIO7。两次 GPIO 调用返回值均未检查，日志仅打印 core0。 |
| I2C/配置 | `_6` 参数、SCL/SDA、Clock、SE ownership、固件协议/模式、0x4F ACK、写入及真实读回。若这些失败，通路可能仍处于默认/复位后状态。 |
| eUSB2 PHY | ref clock、LDO、reset、eUSB2 序列/DTB表和 eUSB 侧握手。`DC70` 有硬编码寄存器配置，但 DT 表失败也继续，末尾 `DDD4` 无条件返回1。 |
| EUD/平台分支 | `E1C8` 检测 EUD。HS 初始化 `8308` 对平台值15走 rumi 路径、16跳过普通路径；`E0C4` 的 rumi 分支仅打印禁用并返回0。不能为了绕过失败强制 rumi；其设计不是实体机 PHY 修复。 |
| 控制器设备模式 | 实际 DWC3 core clocks/电源域、软复位结束、设备角色、USB2 PHY 未被错误挂起、Run/Stop真正开启。此部分需结合 Usbfn/UsbDevice 的实际实现继续验证，不能由 USBConfig 静态结果替代。 |
| event 通路 | event buffer 地址/长度、SMMU、DMA/cache、DEVTEN及软件轮询/中断正确；零事件也可能是设备事件未进入 CPU，不一定是没有D+上拉。 |

`usb_phy_init_success lane:1` 至少不是端到端握手证明：本次 `DC70` 返回路径有上述宽松成功语义，而且 lane 通常还涉及方向/其他 PHY，不应据这一行断言 repeater 正常。

### DTB 不可访问的两类后果不能混为一谈

- I2C 配置节点缺失：`10788` 返回 NULL，打开失败（本地 open 会返回0x1C），不会正常到达本次 write-failed 路径。
- PHY 配置节点/`table` 属性缺失：`DDE4` 返回非零；`DC70` 打印 `usb_shared_xbl_dtb_node_init dtb inaccessible` 一类信息后，仍可继续硬编码/默认处理并返回1。**当前没给出这条日志，不能声称已经发生，但它确实可能被成功日志掩盖。**

### ABL 交接的特殊风险

1. 同一 SE 从 ABL/Linux 的 GPI/DMA/shared 使用方式切入 UEFI 的 FIFO/轮询库，协议、路由、ownership 和活跃命令可能不一致；已有固件的快速返回尤其值得检查。
2. Clock/NPA 引用计数属于软件客户端，不能假定 ABL 的物理状态一直保留，或本地新客户端 vote 的后端必定完成。
3. 初始化调参只在 `891C` 一处直接调用；后续 PHY 路径 `81AC/83D4` 又调用 repeater reset。`81AC` 后仅保存返回值继续，`83D4` 后同样不依据返回值阻止后续初始化；复位函数内部也不检查两次 GPIO 操作的返回值。本模块这两条 reset 后没有再次直接调用 repeater init。若 reset 会恢复寄存器默认值，早期成功写表也可能随后丢失；**芯片实际复位语义仍需读回验证**。
4. 已有的 SPMI 跳过异常办法不等于 GPIO/LDO 写入真实发生。不能扩大 fake-DONE 或伪造 I2C 成功，否则诊断会把“没做成”误当成硬件就绪；这里只强调已知绕过措施的证据边界，不重开 PMIC 排障。

## 5. 最小上机验证方案（本次均未执行）

### 第0轮：只加取证，不改硬件语义

记录 load base 和每个阶段时间，至少在以下位置打印前后标记：

- `E868/E86C`：repeater i2c_open 前后，原始返回值、handle。
- `E9C8/E9CC`：第一项写前后，原始 status。
- `113F0`：失败时的 **原始 M_IRQ_STATUS**；该函数随后会 clear IRQ，事后读取可能丢失失败原因。取消/中止处理也会改变状态。
- `81AC/83D4`：repeater reset 前后，GPIO协议真实返回值；I2C可用后，比较复位前后06/07/08读回。
- `DDE4`：PHY DT 表处理返回码，而不只看最终“success”。

在每次传输前记录有效 SE base、源 Clock ID/实际频率及使能状态、`+1000/+258/+E18/+E1C`，以及 SCL/SDA 配置。针对共享硬件，MMIO读也需有访问权限与异常取证，不使用“读失败伪造0”的办法。

**最小4字节日志补丁：**

```text
file/RVA 0xE9D0
old A1 C3 5F 38    LDURB W1,[X29,#-4]
new E1 03 00 2A    MOV   W1,W0
```

保留后面的 BFI，失败打印改为 `(reg<<16)|(status&0xFFFF)`。原日志标签仍叫 reg|data，**本轮必须按 reg|status 解码**：`status = 打印十进制数 & 0xFFFF`；例如 register06/status22 打印393238（0x60016）。它不绕过失败，不改变总线事务，只改变失败日志参数。

原 USB 基线输出 SHA：`e9bb78eb5ba33603986be980bb11dea1e9ee5cd2df57bc38e6f407e89e4e8cfc`。
已有 EBS 补丁基线的对应输出 SHA 及所有旧字节见 JSON。此前 `5348` 的 EBS IOMMU detach 补丁不解释当前 EBS 前的无事件。

### 第1轮：按真实状态分流，只改一个变量

**若真实 status=22 / 主 IRQ bit10：**

- 优先检查两路 repeater电源、reset真实高电平、0x4F与SCL/SDA、实际源频率/时序。
- 不通过加长超时或把 NACK 当成功来修复。
- 若希望检验“Mu重置破坏ABL遗留状态”，可独立做保留复位实验，见下方补丁；它不能代替真实供电/寄存器读回。

**若真实 status=10、无完成事件，且读到 DMA_MODE_EN 非零：**

- 先确认没有活跃命令/总线事务、没有其他执行环境持有该 shared SE；必要时停止本轮，不抢占。
- 在 I2C core 初始化的模式切换位置，使用已经确认的有效 B，按该版 GENI 的 idle/切换要求，把 `B+0x258` 清0并读回，保持本地库所需的 `+E18/+E1C` 路由状态，然后只重试一次原命令。
- **不是推荐Silicium启动最早期盲写0x994258**：那里可能还没有映射、时钟、权限或共享所有权。
- 不首先强制整段固件重载，不清整个 QUP/GPI，不动其他 I2C设备。

**若 open/Clock 阶段失败：**

- 在 Clock协议可用后、第一次 `i2c_open` 前，Silicium侧可仅对实际 `_6` 节点中的 common clocks、SE clock/电源域建立必要 vote，并记录所有返回值及 ClockOn/频率读回；作用与现有 `11940` 对照。
- 当前库本来已调用组件使能，重复开钟只是定位交接/vote生命周期问题的实验，不能预先认定缺少某个 GCC寄存器写。
- 不凭 Android数值clock-ID编造 UEFI clock名，不顺带改变频率、复位整个wrapper或打开全部SE。

**只有取得真实 TCSR配置并证实锁/ownership不匹配后**，才考虑在正确安全权限与共享协议下按该BSP规则恢复它；如果HYP/安全侧不允许，普通MMIO写不会构成有效“解锁”。本报告不提供未经证据支持的TCSR写补丁。

### 独立实验A：不重新拉 repeater reset，测试ABL遗留状态

```text
file/RVA 0xE358，8字节
old FD 7B BD A9 F5 0B 00 F9
new 20 00 80 52 C0 03 5F D6      MOV W0,#1 ; RET
```

原USB基线输出SHA：`06a52fa15b3c54c6e4aaca35ce91da8de1244ea9c74b353d1cb7dfe71435ccac`。

此实验只跳过该函数的GPIO复位与其打印/协议定位，不关闭eUSB PHY自身复位、USB core reset或NPA/LDO动作；不保证状态保留。若ABL已留下不可用状态，跳过复位反而可能更差。若出现枚举，只能支持“此复位/交接有影响”，还要验证为何、在何时重配；不能当永久修复。其返回1是函数的通常成功布尔值，**不是硬件真的已复位的证明**。

### 独立实验B：I2C确实工作后，匹配device而非host参数

```text
file/RVA 0x166B5: 22 -> 00       ; reg07
file/RVA 0x166B7: 63 -> 62       ; reg08
```

保留 `06=40`。原USB基线输出SHA：`911bba5fd5741f65dccaa8229a341a1d1da8a3c07b053f4ca658e3fa8d6bff10`。

仅在0x4F传输成功、真实读回且确认loader要求device模式后考虑；对host用途不适用。先确认复位之后实际生效，不能把改表后仍然NACK解释为这两个参数无效。

### I2C/PHY证据正常却仍零事件时

此时才进一步检查实际Usbfn/UsbDevice实现；本次没有反汇编它们，以下为标准DWC3取证清单，不是已确认的该镜像执行路径：

- GCTL、GUSB2PHYCFG、DCFG、DCTL、DSTS，确认设备角色、软复位完成、USB2 PHY状态及 `DCTL.RunStop`。
- GEVNTADRLO/HI、GEVNTSIZ、GEVNTCOUNT、DEVTEN及event buffer真实物理地址/SMMU/cache条件。
- 若确认实际core base与DT一致，常见DWC3偏移为 GCTL `+C110`、GUSB2PHYCFG0 `+C200`、event0 `+C400..C40C`、DCFG/DCTL/DEVTEN/DSTS `+C700..C70C`；先匹配该版core及驱动实际地址再读。
- `GEVNTCOUNT>0`而HandleEvent持续无消息，优先查事件读取/解析；计数始终0则继续区分未连接、未Run、复位/电源/PHY及DMA事件写入受阻，不能仅凭0确定是哪一种。

以上均是待用户执行的诊断，不把RAM启动视为对硬件无影响的安全操作。共享总线模式切换、GPIO、供电及USB寄存器写都会改变硬件，可能影响其他外设；先取证，单变量、可撤回，勿扩展至存储或全局安全寄存器。

## 6. 约10秒复位仍未定位

本段I2C轮询与cancel/abort的等待边界不能直接解释为10秒，也没有在以上路径发现显式SYSTEM_RESET作为常规错误出口。不能因此排除别处ResetSystem、平台看门狗、安全侧复位或异常。

建议并行记录loader轮询存活标记、真实经过时间、异常ELR/FAR/ESR、已知ResetSystem入口调用和平台复位原因。无USB事件与随后复位可能有关联，也可能是两个独立问题；目前没有设备证据证明共同根因。

## 验证记录

- 按原USB完整SHA及大小检查输入，逐一核对所列PE节的文件偏移/RVA。
- 对证据路径的4004个USB指令字与当前文件逐字节比对。
- 独立I2CDxe的IRQ译码块与USB对应块逐字节一致。
- 通过llvm-mc再次反汇编两个指令补丁，确认为MOV W1,W0及MOV W0,#1; RET。
- 三个独立实验均只在内存变更，验证旧字节、长度、变更范围，以及原始/EBS两种输入的完整输出SHA；没有写补丁EFI。
- 追加复核：重新运行检查脚本通过；报告内三个原始基线输出SHA均与JSON一致，`0x60016=393238`、`0x64000=409600` 算术核对通过；复位返回处理与轮询IRQ配置分支已回看指令。
- 本次新增/写入文件均在 `E:/IOS/thor-uefi-full/analysis/`；没有修改项目源码、vendor文件或现有 `patch_thor_vendor.py`。
