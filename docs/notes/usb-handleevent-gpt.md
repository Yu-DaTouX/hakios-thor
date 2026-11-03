# thor 首次 HandleEvent 不返回：静态追踪与最小验证

## 结论先行

**最新供电追加结论：** 已确认可供loader使用的VREG/GPIO协议入口（详见第11节），并发现 `usb_shared_repeater_reset` 只切换GPIO外设EN_CTL，**没有配置输出方向/高电平**；这为复位配置遗留问题提供了具体检查点。UsbConfig会请求usb_hs1/usb_ss1的NPA状态，但尚不能证明它们覆盖ldob2；这份镜像的EBS回调本身不直接撤这些电源请求。优先做LDO2/GPIO7真实读回，勿将假成功或手动RUN_STOP当作完整链路验证。

**已定位首次 HandleEvent 的真正工作：它不是单纯“等 USB 事件”，而是第一次完成连接检测及 DWC3 启动；最后才设置 RUN_STOP。** 因此 StartEx 后 `RUN_STOP=0 / DEVCTRLHLT=1 / GEVNTCOUNT=0` 本身不能定位故障，也不能以“没有上拉”反推一定是 repeater。

**没有在这条已解析同步路径中找到“RaiseTPL(31) 后无超时等待某个 USB/GCC 寄存器位”的代码。** 找到的 DWC3、端口检测及 SPMI 硬件轮询都有次数上限；SPMI 包装提升到的是 **TPL_CALLBACK=8**，不是 HIGH_LEVEL。最明确的关中断区间反而是 **延迟 DMA 内存分配时修改页表、TLBI/cache/MMU**，其中可能在单条访存/屏障/系统指令上停止，不一定存在可加超时的循环。

**尚不能静态确认根因。** 对CPU不返回的问题，仍用阶段检查点分开以下三段；物理供电/复位另按最新第11节优先取证，不盲改I2C或解锁TCSR：

1. `Usbfn:628C/6290` 的 ChargerPort，可能进入 PMIC USB → SPMI/原内核锁；这是未被现有 USB/PHY/QUP 读寄存器证据覆盖的后端。
2. `Usbfn:631C/6320` 的 QSCRATCH 改写，包括未单独读过的 `0x0A6F8830`；它仍属已验证 QSCRATCH 块，不是新发现的独立 MMIO 块。
3. `Usbfn:3D2C` 等处的 DMA 分配，尤其 `E794` 的 gDS 属性修改和 `E7A4` 的 vendor 本地页表操作。这是与“随后没有 IRQ 样本”最直接匹配的**已证实关中断机制**；但用户已经成功分配两块传输缓冲，降低了“整个分配机制一调用就坏”的可能性，只剩区间/新分配/缓存复用等条件性问题。

**此排序是取证优先级，不是已证实的概率结论。约 10 秒整机复位仍未找到显式复位调用或确定的复位原因。**

---

## 1. 范围、输入及验证方式

依照最新追加要求，本报告仅写 `usb-handleevent-gpt.md`，**不覆盖另一位分析者的 `usb-handleevent.md`**。任务文件只作为需求资料读取。

项目相对路径均位于：

`Binaries/thor/QcomPkg/Drivers/`

| 文件 | 大小 | SHA-256 |
|---|---:|---|
| UsbDeviceDxe/UsbDeviceDxe.efi | 53248 | `3a084916036e73632e1ca014ae3ce67b68e2a0e7a38464fa705d06aca1289f83` |
| UsbfnDwc3Dxe/UsbfnDwc3Dxe.efi | 98304 | `696a6a9065fec31529034eb437f1e641e86fd6c2c07b462e8610329d4dd0acc1` |
| UsbConfigDxe/UsbConfigDxe.patched.efi | 106496 | `2c90173448c379e87da5b551701c3d9bb2ff51acdedd94db13479eb29233c3e6` |
| UsbPwrCtrlDxe/UsbPwrCtrlDxe.efi | 40960 | `e9534df4a410b2cb3233c64ba8de9dab9b913bb3fb4e1f99547a7ab16b946cdd` |
| SPMIDxe/SPMIDxe.efi | 49152 | `4614a0d4d8877f7f5e2c5f9d64f30a3bd23dfaf59cc3623179e27030d0890518` |

PmicDxeLa 的检查严格限定在**此次 USB ChargerPort 的实际下游**，不是重开已解决的 PmicDxe 启动/SPMI bus1 排障。对应现有输入 SHA 为 `583fe8bfc947cd745e7e54b64de5bbd96cd2d7dc5095a2b6f15a917455615267`。

下文地址均为各自镜像 **RVA**；这些范围的文件偏移等于 RVA，已验证 PE 节及指令字。运行时探针必须加各模块实际加载基址，不能把不同模块的 RVA 混用。

辅助产物均在 analysis：

- `usb-handleevent-gpt-evidence.txt`：六模块关键指令段、哈希。
- `usb-handleevent-gpt-probes.json`：三个独立、**未应用**的诊断补丁，旧/新字节及输出 SHA。
- `gpt-verify-handleevent.py`：逐指令/协议表/补丁输入校验；仅内存变更并生成文本/JSON，不生成 EFI。
- `inspect_handleevent.py`、`gpt-inspect-spmi-usb.py`、相应反汇编与索引。

没有构建、修改项目源码/vendor、生成补丁 EFI 或执行设备操作。未读取 thor.dsc，不宣称实际 ArmMmuLib 等 DSC 绑定已确认。所引 Mu 源码用于核对接口行为，与已执行固件一一对应仍需构建版本信息。

## 2. 协议入口已经实证定位

### UsbDeviceDxe

`.data`：

```text
B0A8  D9D9CE48-44B8-4F49-8E3E-2A3B927DC6C1
B0F8  EFI_USB_DEVICE_PROTOCOL 实例
B110  0000000000001728             ; 实例 +18 HandleEvent
B118  0000000000001A74             ; 实例 +20 AllocateTransferBuffer
B140  0000000000001CE8             ; 实例 +48 StartEx
```

安装路径：

```asm
2028  ...
2044  ADD X1,...,#0xA8            ; GUID @ B0A8
2048  ADD X2,...,#0xF8            ; protocol @ B0F8
2058  LDR X8,[gBS,#0x148]         ; InstallMultipleProtocolInterfaces
205C  BLR X8
```

**HandleEvent=UsbDevice RVA `1728`，StartEx=`1CE8`。** 不是 UsbConfig 的事件回调或 Usbfn 的底层 EventHandler。

`HandleEvent` 主入口：

```asm
176C  LDR X0,[...,#0x450]         ; 已定位的 EFI_USBFN_IO*
1778  LDR X9,[X0,#0x48]           ; UsbfnIo->EventHandler
177C  BLR X9
1784  TBNZ X0,#63,1848            ; EFI_ERROR
1788  LDUR W0,[X29,#-4]           ; USBFN message
178C  CBZ W0,1870                 ; 无消息即正常返回
1798  BL 21FC                    ; 非零消息才进入 UsbDevice 状态机
```

所以在“首次调用不返回”情况下，第一定位点应是 **177C/1780**，而不是先研究 `1798` 后的上层枚举状态机。

### UsbfnDwc3Dxe

在 driver binding 初始化对象中：

```asm
164C  ADD X9,...,#0xE78          ; Usbfn EventHandler @ 2E78
1654  STP X9,X10,[ctx,#0x50]
```

USBFN protocol 位于 `ctx+8`，因此 `protocol+48` 正好是 `ctx+50`。本报告下文 `ctx` 指含 `usbfn` signature 的完整对象，**不是 protocol 指针**。

## 3. StartEx 为什么没有设置 RUN_STOP

UsbDevice StartEx 的调用顺序：

```text
1CE8
  1D00 -> 1FAC                   Locate EFI_USBFN_IO（已存在则直接返回）
  1D14 -> protocol+78            StopController -> Usbfn 3308 -> 609C
  1D24 -> protocol+70            StartController -> Usbfn 3300（直接成功返回）
  1D4C -> 3CE4                   初始化 descriptor set
  1D5C -> 2094                   初始化 UsbDevice 状态机
  1D7C -> protocol+90            ConfigureEnableEndpointsEx -> Usbfn 2580
```

`Usbfn:2580` 调 `609C` 清旧连接/队列、保存描述符并 `8418` 建立 SS/HS descriptor 信息，最后 `260C -> 6080`：

```asm
6080 MOV W8,#1
6084 STR WZR,[ctx,#0x184]
6088 STRB WZR,[ctx,#0x189]
608C STRB WZR,[ctx,#0x18A]
6090 STRB W8,[ctx,#0x180]         ; 软件启用，允许事件处理启动硬件
6094 STR XZR,[ctx,#0x190]
6098 RET
```

其中 `ctx+181` 在 `609C` 清零，意味着“尚未执行本次连接初始化”。**没有在此调用 `3868 CoreInit` 或置 DCTL bit31。**

因此用户的 StartEx 后寄存器值，与这套延迟启动设计相容。`DCTL=00F00000` 不能说明本轮已执行 `38F4`；它也可能是交接遗留状态。

## 4. 首次 HandleEvent：完整同步主干及条件分支

```text
UsbDevice 1728
  177C -> Usbfn EventHandler 2E78
    2F24 -> CA40                检查 message queue 是否为空（RAM链表）
    若空：2F3C -> 63C0          延迟硬件事件处理
      检查 ctx+180             未启用则直接返回
      检查 ConfigProtocol+90   非零时绕过常规连接状态查询，直接按连接处理
      否则：6480 -> ConfigProtocol+30
        UsbConfig 14D0 ->61F8
          62A4 ->2CD8           将 core type 映射为 core index
          6384 ->B210           读对象 +10 的缓存连接状态，非MMIO
          6408 写布尔连接结果
      初始 ctx+181=0 且连接成立：64D0 ->61E0(ctx,1)
        6200 将 ctx+181设为1
        若 ConfigProtocol+90非零：6214清端口类型，直接6314
        否则：628C ->EA0C ChargerPort
          ->UsbPwrCtrl +20 ->15A4 ->4660
          条件后端详见第5节
          若持续BUSY类型8：最多101轮，轮间Stall(10000us)
        631C ->E99C              QSCRATCH连接/会话相关位改写
        6324 ->3868              DwcCoreInit
          38A0 ->89E4           读core硬件参数、分配软件事件buffer表
          38C8 写DCTL.CSFTRST
          38DC ->AA10           有界等待DCTL bit30清零
          配置global/device/PHY接口/FIFO寄存器
          3C54 ->gRT.GetVariable("UsbfnMaxSpeed")
          3CEC ->925C           EP0 StartNewConfig命令
          3D0C ->AA10           有界等待EP0 DEPCMD.CMDACT清零
          3D2C ->E958           第一次需要时分配事件DMA缓冲
          3D58 ->8C78           配GEVNTADR/SIZ/COUNT
          3D7C..3EF0            EP0 OUT/IN配置、resource、TRB环分配
          3F00 写DALEPENA=3
          3F08 ->6B64 ->6F44     初始化控制状态机、准备接收8字节SETUP
            ->950C/9668/9DA8    构造并提交EP0 StartXfer
            ->AA10              有界等待命令完成
          3F1C ->20E4           排入 BusAttach 软件消息
        633C 读DCTL
        634C ORR W1,...,#0x80000000
        635C ->C004             真正写DCTL.RUN_STOP=1
      返回2F3C的调用者
    首次空队列分支本次可返回NoEvent；新排入的Attach可在后续调用取出
  有非零Usbfn消息后才调用UsbDevice状态机21FC
```

**关键修正：UsbConfig 的 `GetSSUsbFnConnStatus` 是缓存读取。**

```asm
UsbConfig 637C LDR X0,[core_entry,#0x20]
          6384 BL B210
B2A8 LDR X8,[SP,#0x10]
B2AC LDR W8,[X8,#0x10]           ; RAM对象里的状态，不是VBUS MMIO
B2E0/B2F0/B300/...                ; 映射1/2/0/3
```

当前 Attach/UFP 日志有助于解释缓存为何成立，但没有给出调用前**实际对象字段**。建议记录这几个字段，而不是仅凭旧日志指定分支：`ctx+180/+181/+198`、`*(ctx+A8)+90`、`*(ctx+A8)+88`、`ctx+1E0`。

另外，**这里并不直接重新调用 repeater_init、shared I2C、PHY init、Clock vote 或 GPIO reset**。那些步骤已经由 USB 初始化事件/driver binding/平台配置路径做过。用户看到两次 repeater reset 日志，不能据此断言首次 HandleEvent 又必经这些操作。

EUD enable=0、EUD detect=1 是不同地址/位的证据；不能把后者直接当作此处 ConfigProtocol+90 的布尔值。

## 5. ChargerPort 的真实下游与可见边界

`Usbfn:EA0C` 定位的 GUID：

`E07DF17E-E79E-4150-9378-50623A14994A`

已在 **UsbPwrCtrlDxe** 定位到实际协议表 `80E8`，其 `+20=15A4`，随后进入 `4660 UsbPwrCtrlLib_GetHSUsbChgPortType`。不能沿日志中旧名称 `PmicSmbchgProtocol` 就直接猜是某个 ChargerEx 驱动。

`4660` 根据运行时 port config 选择 primary，失败后可尝试一次 secondary：

| 后端配置值 | 调用 | 已追到的行为 |
|---:|---|---|
| 6 | `471C ->56E0` | 输出端口类型1并返回成功；**无MMIO、无等待** |
| 2 | `470C ->530C` | 查询另一个 PMIC USB 协议 `AE6AE96E-483F-42AE-9CC1-9FAC1B584728`，调用其 `+28` |
| 其他 | 分支失败/secondary | 有界软件逻辑，不是硬件无限等待 |

PMIC USB 协议提供者核对为 PmicDxeLa：注册点 `12ED4/12ED8`，协议表 `2C460`，`+28=204C4`。

```text
PmicDxe 204C4
  20538 ->23DE0                 读charger-detection状态
    ->8290/82A8                 PMIC寄存器读包装
      本地配置选择1B5D0外部SPMI协议，或1F288本地实现
  若状态就绪：2058C ->23E6C     再读端口类型
  未就绪：Stall(0x30D40us=200000us)，最多约5次
```

PMIC 寄存器地址来自运行时 PMIC/charger 配置结构（`23E18..23E38`）；仅凭本镜像不能给出本次 bus、SID、APID 的唯一值。**不能把历史 `0x0C718008` 直接当成本次 USB 读取必达地址。**

若走外部 SPMI：

```asm
SPMIDxe 141C MOV W0,#8
        1440 LDR X8,[gBS,#0x18]   ; RaiseTPL
        1444 BLR X8              ; TPL_CALLBACK=8
        1468 BL 2760
        1478 LDR X8,[gBS,#0x20]
        147C BLR X8              ; RestoreTPL
```

`2760 ->1FE4` 还会获取原 kernel LockIntf 的锁，释放在 `27D4 ->2018`；这是依赖原调度器/锁 ABI 的同步外部调用。原锁内部可能阻塞，当前二进制只能证明调用存在，不能证明这次发生争用或它持有 DAIF.I。

**PmicGlinkDxe：在这条已解析同步 ChargerPort/缓存 GetConn 主路径中，没有确定的直接调用链。** UsbPwrCtrl 的某些状态由其他异步路径更新，并不等于本次查询会发 GLink。未把整个 GLink/IPCC/AOSS 驱动都列为“首次必经MMIO”，也未虚构其寄存器地址。待现场协议指针/PC若指向该模块再收窄分析。

## 6. 所有已定位的等待与 IRQ/TPL 边界

### 6.1 硬件/端口轮询：没有发现无界等待

以下覆盖已展开的首次连接、CoreInit、EP0启动以及ChargerPort/SPMI事务等待；**不包括运行时未知协议实现、异步通知和原kernel函数内部的所有行为**。

| 模块/循环 | 等待对象 | 数值地址（core base=0A600000时） | 边界及IRQ状态 |
|---|---|---|---|
| Usbfn `38DC ->AA10` | DCTL bit30 CSFTRST清0 | `0A60C704` | 传参500000us；每轮Stall10us并计数，无本地关IRQ |
| Usbfn `3D0C/3E24/3E78 ->AA10` | EP0 OUT/IN DEPCMD bit10 CMDACT清0 | `0A60C80C / 0A60C81C` | 每次500000us，有计数 |
| Usbfn `6F44:7034 ->AA10` | EP0 OUT StartXfer命令完成 | `0A60C80C` bit10 | 500000us，有计数 |
| Usbfn `9DA8:A034 ->AA10` 条件路径 | 传输启动DEPCMD bit10 | `base+C80C+physical_ep*10` | 10000us；初始RUN_STOP=0分支可走此处 |
| Usbfn `6284..62C4` | ChargerPort返回的类型8“尚未完成” | 软件输出，不直接轮询DWC3 | 最多101次；每次后端本身另有开销；非本地HIGH_LEVEL |
| Pmic `2052C..20608` | charger detection status | 经PMIC/SPMI，配置动态 | 最多约5次200ms；不是无限循环 |
| SPMI `394C..3970` | 事务STATUS非0、DONE bit0及error位 | 见下方公式 | W23=1000，每次1us；有计数；包装TPL=8 |

`AA10` 的直接证据：

```asm
AA54 LSR X26,X8,#35              ; 从传入us换算循环预算
AA58 MOV X0,X21
AA5C BL BFCC                    ; MmioRead32
AA60 BICS WZR,W20,W0
AA68 CMP W8,W19,UXTB
AA6C B.EQ AA94                  ; 满足位条件
AA78 LDR X8,[gBS,#0xF8]          ; Stall(10)
AA7C BLR X8
AA80 ADD W8,W24,#1
AA84 CMP W24,W26
AA88 MOV W24,W8
AA8C B.NE AA58                  ; 明确次数上限
```

因此“DCTL bit30不清/端点命令不完成”可以使启动失败，但**在访存和Stall均能完成时，不应靠这段代码无界停住**。不要对已有500ms预算误补“加超时”，更不要直接NOP错误判断伪装成功。

SPMI事务中，以驱动选择的 controller base 为 `R`、channel/APID为 `c`、执行环境编号为 `ee`，已核对两种状态窗口（追加供电分析时纠正：observer stride 是 EE，不是 priority；priority 编码在 CMD bit26）：

- read/observer状态：`R + (ee<<15) + (c<<5) + 0x40008`。
- write/RW状态：`R + (c<<12) + 0x100008`。
- command相应为上述STATUS地址减8；数据窗口另在同一计算出的通道窗口。
- 超时/错误还会读 `R + controller_index*0x5000 + 0x2C028`（`3A78..3A88`）。**该错误路径的MMIO不能因STATUS被fake-DONE就自动认为也安全。**

历史的 SPMI abort-skipping 不保证上述所有窗口、原kernel锁或命令事务本身安全；但也不能把本次挂住直接归咎于已修过的bus1故障。

### 6.2 最明确的关中断区间：DMA内存/页表

事件缓冲/EP TRB需要时：

```text
3D2C / 3E9C ->E958 ->E908 ->E604
  E72C gBS.AllocatePages（若缓存池没有适合的空闲块）
  E768 gDS.GetMemorySpaceDescriptor
  E794 gDS.SetMemorySpaceAttributes(base,len,2)
  E7A4 ->DF84 ->DFC4 ->DDE8       vendor本地置execute-never
  E7CC cache range maintenance
```

`2` 是 EFI_MEMORY_WC；ARM如何映射该cache类型取决于实际CPU协议实现。**不能将跳过整个cache属性设置当成安全修复**，否则DMA一致性可能出错。

明确的本地关IRQ区间：

| Usbfn RVA区间 | 行为 | 无界硬件轮询？ |
|---|---|---|
| `DE74` 至条件 `DEB8` | DAIFSet#3，清旧页表项、cache维护、TLBI，写新项 | 没有寄存器轮询；`F454/F498` 内含DSB/TLBI |
| `E3DC` 至条件 `E404` | 拆分页表block的另一分支，DAIFSet#3、break-before-make | 没有寄存器轮询 |
| `E46C..E574` | 保存DAIF后DAIFSet#F，特殊live entry替换，**暂时关闭MMU和cache相关位**，写PTE，TLBI后恢复 | 没有寄存器轮询；可能停止在访存/屏障/被陷获系统指令 |

代表指令（EL1分支）：

```asm
E468 MRS X4,DAIF
E46C MSR DAIFSet,#0xF
E474 DC CIVAC,X0
E478 DSB NSH
E494 MRS X8,SCTLR_EL1
E498 MOV X9,#-0x1006
E49C AND X9,X8,X9
E4A0 MSR SCTLR_EL1,X9            ; 清M/C/I相关位
E4A8 STR X1,[X0]                ; 无MMU时写页表项
E4C0 TLBI VAAE1IS,X2
E4C4 DSB NSH
E4D4 MSR SCTLR_EL1,X9            ; 恢复/使能相关位
E574 MSR DAIF,X4
```

**这些是RAM页表地址及系统寄存器操作，不是GCC/TCSR/PHY MMIO。** 在Gunyah/stage2及Mu页表布局下，地址恒等映射、descriptor属性、正在执行/栈所在block的处理、TLBI/屏障及cache维护是否都合法，静态代码无法替设备回答。

当前用户已成功调用两次 AllocateTransferBuffer：

```text
UsbDevice 1A74 ->UsbfnIo+60
Usbfn 324C:3270 ->E958（与上面是同一分配器）
```

因此不是“首次调用E958必挂”。但这两块是仍占用的buffer，后续事件buffer或TRB可能另申请页面、碰到不同2MiB block，或走不同缓存池分支；不能完全排除。

### 6.3 HIGH_LEVEL、ASSERT和RAM循环，不伪造寄存器等待

- 已审计的 UsbDevice/Usbfn/UsbConfig 首次主路径没有直接 `RaiseTPL(31)` 包住硬件poll的调用。
- 所读Mu `Gcd.c`、`MemData.c`、`Pool.c` 中，GCD/内存/Pool锁初始化均为 **TPL_NOTIFY=16**，不是31。`Event/Tpl.c` 只有提升至HIGH_LEVEL才明确关IRQ。不能把TPL16/8都视作DAIF.I=1。
- Mu CPU属性接口可能进入 `ArmReplaceLiveTranslationEntry` 的DAIF临界区；已读当前源码的替换汇编，机制与vendor本地helper相似，但**不是同一段机器码、未证明实际DSC绑定**。
- Usbfn `2FD8`（队列矛盾）、`2174/21B0`（状态/消息节点错误）、`BFF4/C02C`（不对齐MMIO访问）、`CA3C/CA8C`（无效链表）等是ASSERT后的永久自环，**不是等待硬件位**。合法参数与正常链表下不应到达；默认也没有本地关IRQ，除非上层已带着DAIF或异常状态进入。
- 软件链表遍历如缓存分配器 `E654..E6A8`、队列/描述符/TRB循环没有墙钟超时，依赖链表终止/长度正确；损坏时可循环。但它们不是“等某寄存器/位”，也不能仅据此证明IRQ会停止。
- 还存在调用到gBS/gDS/gRT或原kernel期间的实现内部行为，以及RestoreTPL时运行的其他通知。没有现场PC和实际绑定，不能静态穷尽所有外部函数的内部临界区；本报告明确保留这一边界。

## 7. MMIO清单：哪些是新块，哪些不是

### 首次同步连接/CoreInit中确认的直接MMIO

| 位置 | 地址/范围 | 相对于现有证据 |
|---|---|---|
| `E99C` | `0A6F8810` 两次RMW（OR bit20、bit28） | 用户已读；**读通不等于本次写入后状态永远不变** |
| `E9C4..E9CC` | `0A6F8830` RMW OR bit24 | **同一个QSCRATCH块中的另一word**，不是新块；未单独读过 |
| `89E4` | `base+C120 / C144` 硬件参数 | DWC3 core同一块，但此前未列出这两项值 |
| `3868` | `C100/C104/C108/C10C/C110/C120`，`C200/C2C0`，FIFO `C300..C3FC` | DWC3 core内的配置/读回，不是外部GCC |
| device/event/endpoint | `C700/C704/C708/C70C/C720`，`C400..C40C`，EP0 `C800..C81C` | 读过部分status，但尚未证明复位、命令、事件DMA实际正常 |
| 可选PMIC USB后端 | SPMI controller/channel、错误窗口 | **现有USB/PHY/QUP探针未覆盖的块**；地址依赖运行时配置 |

以本机 `base=0A600000` 代入。例如 EP0 CMD为 `0A60C80C/0A60C81C`，硬件参数为 `0A60C144`。

### 本次首次主路径未证实直接触及的块

- GCC `001xxxxx` 的 USB GDSC、clock/reset。
- TCSR `01FCxxxx`、AOSS/IPCC `0C2xxxxx` 的新寄存器。
- QUP/GENI I2C SE5 `00994000` 的再次配置/传输。
- PMIC GPIO reset 与 repeater寄存器写。
- `088E3000` eUSB2、`088E8000/088E9C00` QMP PHY的整段重新初始化。

它们可能在先前 `QCOM_USB_INIT_EVENT`/driver binding中执行过，也可能被未解析的外部回调间接访问；**不能在没有调用边的情况下编造成本次必经**。特别是cache状态查询 `B210` 并不读取Type-C/GLink硬件。

用户已读成功的 `088E2000=0`、`0C276000=1` 等证据不应被忽略；但它们不验证页表操作、SPMI通道、变量服务、DWC3 soft reset完成或命令/DMA写入。QUP可读也不证明0x4F从设备ACK，不过现有I2C写失败现在应降为“枚举可能还有第二个问题”，不作为首次HandleEvent不返回的已证实原因。

## 8. 按证据强度排序的候选

| 优先级 | 候选 | 支持点 / 反证与限制 |
|---|---|---|
| A：最先分段 | ChargerPort→PMIC/SPMI/原kernel锁 | 新连接首先执行；未覆盖的后端；ABL/HLOS后权限及调度器ABI均敏感。**但可能选择无MMIO的后端6，且SPMI提升TPL8，不等于已找到关IRQ死循环。** |
| A：IRQ消失机制最明确 | 后续新DMA分配的属性/页表/cache/TLBI | 本地机器码明确DAIFSet，特殊路径还暂时关MMU；如果屏障/映射更新出问题，直接解释无IRQ样本。**两块传输buffer已分配成功是重要反证，不能直接判为通用分配器故障。** |
| B | QSCRATCH改写，特别8830及写8810后的状态 | 早于CoreInit且无函数级超时；单条MMIO可卡在HYP/总线。**同块已读通，降低整块不可访问的可能；不称其为新块。** |
| B | DWC3复位/端点配置及gBS.Stall内部 | RUN_STOP前必做；先前只读status没有验证复位/写入。**poll已有500ms/10ms上限；若无限不返，需要访存/Stall/异常处理本身不返或另一后端，而非仅bit不翻转。** |
| B/C | `GetVariable(UsbfnMaxSpeed)`外部后端 | CoreInit中同步调用，静态看不到其内部是否SMC/等待；此前StartEx成功不覆盖此变量读取。没有现场证据说它有问题。 |
| C | 队列/allocator metadata损坏、ASSERT、通知重入 | 都有代码可能性，但暂无坏指针/ASSERT/PC证据；不应先改整个原scheduler或禁用所有timer。 |
| 不是当前优先根因 | repeater调参差异、I2C NACK、PHY默认值 | 可解释后续不枚举，不能单独解释已验证主调用路径内不返回且IRQ消失；不能用它替代当前定位。 |

在以上被分析入口中未发现常规失败出口直接发出PSCI SYSTEM_RESET或gRT.ResetSystem。10秒可能是平台/安全侧看门狗等，但**未读到复位原因，仍是假设**。

## 9. 最小上机验证：先取“最后完成的指令段”

以下为供用户实施的计划，本次未执行。

### 9.1 第0轮：少量RAM阶段标记，别再只等定时器采样

定时器已不进时，必须用**关IRQ也能完成的已有可靠输出/预留RAM breadcrumb**。不要在临界区新增分配、LocateProtocol、任意SPMI/串口MMIO；不要强行 `DAIFClr` 掩盖问题。用少量固定标记、记录原值，尽量不改时间行为。

建议按照二分法分轮加入，不必一次插几十个：

| 模块RVA：前 / 后 | 意义 |
|---|---|
| UsbDevice `177C / 1780` | 是Usbfn调用不返，还是上层状态机 |
| Usbfn `2F3C / 2F40` | 延迟连接/初始化整段 |
| Usbfn `6480 / 6484` | UsbConfig缓存连接查询 |
| Usbfn `628C / 6290` | ChargerPort |
| Usbfn `631C / 6320` | QSCRATCH改写 |
| Usbfn `38A0 / 38A4` | 第一次普通pool分配/硬件参数读取 |
| Usbfn `38DC / 38E0` | soft-reset等待 |
| Usbfn `3C54 / 3C58` | UsbfnMaxSpeed变量服务 |
| Usbfn `3D2C / 3D30` | 事件DMA缓冲分配 |
| Usbfn `E794 / E798` | gDS cache属性修改 |
| Usbfn `E7A4 / E7A8` | vendor本地XN/页表修改 |
| Usbfn `3E9C / 3EA0` | EP TRB分配，可能执行两次 |
| Usbfn `3F08 / 3F0C` | EP0 SETUP准备/StartXfer |
| Usbfn `635C`、MmioWrite32入口`C004/C038` | 最终RUN_STOP写入；调用是尾跳转，没有普通返回到635C+4 |

对页表临界区，在进入前记录DAIF、CurrentEL、TTBR0_ELx、TCR_ELx、MAIR_ELx、申请区间、PTE指针/旧新值、当前PC/SP；不要在MMU临时关闭期间调用C格式化打印。若“前标记有、后标记无”，应区分停在cache维护、PTE写、TLBI/DSB还是随后的取指/栈访问。

同时检查采样器自身是否还armed、GIC是否被改、异常处理是否递归；“没有IRQ样本”很强，但不是DAIF.I必为1的直接测量。

### 9.2 无需先写硬件的三个前置试验

1. **读取真实软件分支字段**：通过Usbfn protocol指针减8得到ctx，核对signature后读 `+180/+181/+198/+1E0` 和Config对象`+90`。不要仅按旧日志强制attach。
2. **同样参数预读变量**：在HandleEvent前读 `UsbfnMaxSpeed`，GUID `882F8C2B-9646-435F-8DE5-F208FF80C1BD`，data size=1。它是只读接口，但后端仍可能执行SMC/存储等，不能当纯RAM操作；若它自己不返即直接定位该服务。
3. **DMA缓存池预热**：在StartEx之后、HandleEvent之前，额外通过同一USB协议分配3块0x1000 buffer，随后用匹配FreeTransferBuffer释放，记录每步。事件buffer1块及两个TRB环通常各需1页；vendor释放只是标记该缓存块空闲（`E8C0`），后续可以复用，绕过新页属性更新。用户原先两块尚占用的传输buffer不等价于这项测试。只支持定位分配/属性路径，不能保证缓存一定命中或单独证明哪条TLBI有问题。

**不建议当前直接提前开SE时钟、释放TCSR锁或重跑repeater。** 主调用链没有这些直接调用；这些改变会增加变量，且不修复页表/ChargerPort后端问题。

### 9.3 三个独立、可精确验证的字节实验

统一输入为原始 **UsbfnDwc3Dxe.efi**：

`696a6a9065fec31529034eb437f1e641e86fd6c2c07b462e8610329d4dd0acc1`

不要误打在UsbConfig镜像；也不要将三项一开始叠加。完整old/new/hash已写JSON，脚本仅内存验证，没有生成EFI。

#### 实验A：只隔离ChargerPort后端

```text
file/RVA 0x6284
old 60 7E 41 B9    LDR W0,[X19,#0x17C]
new 23 00 00 14    B 0x6310
```

`6310` 原代码 `STR WZR,[X20]`，采用现有SDP fallback，然后继续QSCRATCH/CoreInit。跳过的是ChargerPort及其BUSY重试，不是直接置RUN_STOP。

输出SHA：`5378f44d040ad77055ecf61b96896c1c6571ab812f85c35c039c4d3431f05eee`。

**仅用于已确认外部供电、UFP设备角色的单次诊断**，不能永久伪造端口/电流类型，更不能启用host VBUS source。如果该分支本来被Config+90绕开，此补丁不会执行，阴性结果没有排除意义。若恢复返回，优先用PC/检查点细分实际PMIC/锁调用，不能宣称SPMI bus1已被再次证实。

#### 实验B：只隔离QSCRATCH 8830读改写

```text
file/RVA 0xE9C4
old 09 21 40 B9    LDR W9,[X8,#0x20]  ; X8=0A6F8810
new 03 00 00 14    B 0xE9D0          ; RET
```

跳过8830的LDR/ORR/STR，保留此前8810的两次改写。

输出SHA：`101e203ec0c1f0a23c462992a059164aaffcb5d0338fff9d3c58fc61e58b173a`。

它可能使某些链路状态不正确，只用于“是否这一次RMW阻塞CPU”的分段。该word仍属已读过的QSCRATCH块；**不建议把再盲读它作为完全无风险的首选实验**，若总线事务不完成，读取本身也会挂。

#### 实验C：只隔离vendor本地XN页表pass

```text
file/RVA 0xE7A4
old F8 FD FF 97    BL 0xDF84
new 00 00 80 D2    MOV X0,#0
```

**保留 `E794` 的gDS.SetMemorySpaceAttributes，不跳过cache类型转换。** 只不再执行vendor自己的execute-never页表pass。

输出SHA：`ddfe79c4be69d150170f847f126e2ce5db315a290ef79cda416611e5873956fc`。

此实验弱化了这些DMA页面的NX保护，仅用于诊断；若gDS的属性修改已经挂住，本补丁当然无效。成功也只能把嫌疑收敛到本地pass及其副作用，不证明所有Mu页表操作都有问题。**禁止用“去掉DAIFSet/屏障/所有TLBI”替代它。**

### 9.4 为什么没有给“无界USB poll加超时”的补丁

因为目前在首次同步路径里没有找到满足该描述的硬件poll。已有poll都有限；如果停在一条 `LDR/STR/DSB/TLBI/SMC`，外围计数超时也执行不到。伪造一个已找到无限等待的结论并打NOP，会掩盖真正问题。

若检查点显示只是 `AA10` 未按预期结束，应记录传入address/mask、计数W24/W26及Stall调用前后；先验证Stall/访存能返回，再谈缩短现有500ms预算。不要跳过CSFTRST或DEPCMD完成检查后让DMA继续运行。

## 10. 完整性与未验证事项

- 协议GUID、实例表、HandleEvent/StartEx、跨Usbfn/UsbConfig方法偏移已交叉验证。
- 已展开首次连接到RUN_STOP前的CoreInit、EP0/事件缓冲及实际ChargerPort后端；SPMI检查仅限该条件下游。
- 关键指令与当前文件逐字节核对；三个补丁的完整输入、原字节、长度、变更范围、完整输出SHA均只在内存验证。分支机器码另用llvm-mc反汇编核对。
- 所有本次写入仅在 `E:/IOS/thor-uefi-full/analysis/`；未改原项目/vendor，未覆盖 `usb-handleevent.md`。
- **尚缺：最后执行PC/阶段、DAIF现场、实际ChargerPort后端配置、SPMI事务配置、gDS/gRT实际实现、分配的页与PTE值，以及平台reset reason。** 在这些证据到来前，不宣称确定根因、补丁能启动或USB能枚举。

---

## 11. 追加：手动置 RUN_STOP 后仍不枚举，优先核查 repeater 电源与 GPIO7

### 11.1 对新证据的判断边界

用户新测量：手动写 `DCTL=80F00000` 后 `DEVCTRLHLT=0`，SS link state为4，10秒内无event count且Windows没有PnP到达。

**供电/复位假设值得优先验证，尤其现有 repeater 写失败、ABL交接、HS-only板级设计这三点一致。** 但需保留两个限制：

1. 前文已证明真正的 event buffer、EP0、DEVTEN和CoreInit在首次HandleEvent里才配置。仅把RUN_STOP置1，**不等于完整DWC3设备初始化**；所以零GEVNTCOUNT不能单独证明eUSB2/repeater断电。
2. 原来的 `393280` 仍只记录 `06=40` 失败，尚未取得USB这笔事务的真实status；不能把它升级成已确认NACK。用户提供的PMIC I2C status22是另一笔事务。

建议将“首次HandleEvent不返回”和“HS物理路径未建立”作为两个可能并存的问题：本节先提供不依赖HandleEvent的供电/复位取证，原先分段探针继续保留。

### 11.2 UsbConfig 确实发了哪些电源请求

本镜像只有两条已定位的PMIC NPA资源名：

```text
14F5B /pmic/client/usb_ss1       client name: usb_ss1
14F78 /pmic/client/usb_hs1       client name: usb_hs1
```

`9D60..9D9C ->A728` 创建同步required client，handle分别在 `17EA0/17EA8`。创建wrapper：

```asm
A750 LDR X0,[SP,#8]             ; resource name
A754 LDR X1,[SP]                ; client name
A758 MOV W2,#0x40               ; REQUIRED client type
A75C MOV W3,#0
A760 MOV X4,XZR
A764 BL DACC
...
DB54 LDR X8,[NpaProtocol,#0x10]
DB58 BLR X8                    ; CreateSyncClientEx，X5为handle输出指针
```

NPA协议 GUID：

`79D6C870-725E-489E-A0A1-27E7A5D0CB35`

- `+10`：`CreateSyncClientEx(resource, client_name, type, attr, ref, &handle)`。
- `+28`：`IssueRequiredRequest(handle, state)`。
- **两者没有额外的 This 参数**，不能把协议指针当第一个参数传进去。

已读取NpaDxe原始表 `120B8`：`+10=1448`，`+28=14A4`；SHA为 `9ced898ce160f69aede9ce1ad93dfef9223e9c280dc3ec99616861eae56e9c09`。

重要返回语义：

```asm
Npa 1448 ... BL 2D00
    1460 MOV X0,XZR
    1464 STR X8,[handle_out]
Npa 14A4 ... BL 3528
    14B0 MOV X0,XZR
```

**协议返回EFI_SUCCESS并不证明client创建成功或硬件电压到位。** 创建后必须额外检查handle非NULL，并读回实际电源状态。UsbConfig的`7FD0`在handle非NULL时调用`DB78`，但不把后端硬件状态转换成可靠的电源就绪结果；多个调用点只保存/忽略返回值。

已确认的请求位置：

| UsbConfig路径 | 请求 |
|---|---|
| `8AD8..8B18`，此初始化参数低8位为0时 | ss1=2、hs1=2 |
| `9DA4..9DE4`，EUD active特例 | hs1=2 |
| `968C`、`96B0` 某电源状态路径 | ss1=1、非EUD时hs1=1 |
| `7C34/7C4C` 普通停止路径 | ss1=0、hs1=0；EUD特例保留HS，只将ss1=0 |

这些是**NPA state数值**，不是“2V/1V”。2是正常初始化所用状态；具体每状态如何映射到RPMh资源，不能脱离实际BSP定义解释。

**仍未静态证实 `/pmic/client/usb_hs1` 或 usb_ss1 包含 ldob2/smpb10。** 在UsbConfig、UsbDevice、Usbfn以及检查的NpaDxe/RpmhDxe/PMIC镜像ASCII资源中，没有找到 `ldob2` 或 `smpb10` 与USB client的直接定义关系。Android DT确认板级供电，但不是XBL/Mu当前NPA依赖表。不能据“投了usb_hs1=2”就宣称repeater的3V rail已被覆盖，也不能据未找到字符串就证明该rail绝不会由其后端打开。

StartEx和Usbfn首次连接路径不直接再投以上两个NPA请求；主要投票发生在UsbConfig初始化/电源状态路径。因此**先前创建失败、BSP漏rail、后台撤票或假成功**都值得用读回区别。

### 11.3 EBS并没有在此镜像中直接把这些NPA请求设0

这一点与“ABL EBS必定关ldob2”的强假设不同，不能混淆：

```text
UsbConfig EBS: 1738 ->5160
  524C 调 core_interface+60，参数 W1=1
  primary core 的+60在884C绑定为9AA0
  9AA0:9B34 检查 W1，非0直接跳过8308
  随后清理软件对象/IOMMU
```

`9AA0` 本身不调用`7FD0`、不发NPA零状态、也不调用repeater reset。**这份UsbConfig的EBS回调没有直接撤usb_hs1/usb_ss1票。**

另一个普通停止/控制器清理路径 `3C18 ->7B60 ->7C34/7C4C` 才明确发零状态。ABL可能有自己的Stop/协议关闭/安全侧电源处理；本次没有ABL EBS运行轨迹，无法证明哪一方把ldob2关闭。不要把“存在普通Stop撤票代码”改写成“已证明ABL EBS执行了它”。此前USB IOMMU detach补丁也不改变这两条NPA请求。

### 11.4 关键发现：repeater reset不是“写GPIO7低，再写高”

UsbConfig `E358`：

```asm
E398 LDR X8,[PmicGpioProtocol,#8]
E39C MOV W0,#2
E3A0 MOV W1,#6
E3A4 MOV W2,#0
E3A8 BLR X8
E3B0 MOV W0,#200
E3B8 BLR [gBS.Stall]
E3C0 MOV W0,#2
E3C4 MOV W1,#6
E3C8 MOV W2,#1
E3D0 LDR X8,[PmicGpioProtocol,#8]
E3D4 BLR X8
```

对应GPIO协议：

`4BC5C6D7-4CA4-8835-D1BC-D29CC2025D4A`

PMIC安装表 `2B4A0` 的 `+8=1A40 ->91AC`。继续反汇编发现：

```asm
91E8 MOV W2,#0x80               ; mask
91F0 LDRH W8,[reg_layout,#0x26]
9208 CSEL W3,#0x80,0,EQ         ; enable bool
9210 B 83F0                    ; masked PMIC register write
```

该GPIO寄存器layout在本文件 `2BA00`，`+26` 的halfword明确等于 **0x46（EN_CTL）**。因此调用切换的是 **GPIO外设的EN_CTL.bit7**，不是输出值位。

**更正此前仅根据参数作出的“reset低/高”简写：本路径仅禁用GPIO外设200us再使能。它没有配置MODE_CTL方向、VIN、输出source/invert，也不检查两次GPIO调用返回值。** 其正常返回1只说明执行到函数尾，不保证引脚真的释放。

若ABL留下GPIO7 disabled、input/不合适的source或有效输出为低，本地enable-toggle不一定修好。因此“repeater无电”和“GPIO7没有被正确驱动”应分开读回，不能只看reset日志。

结合板级DT：PM8350C GPIO控制器起点 `8800`，GPIO7零基index6，预期外设基址 **8E00**。PMIC device index是协议参数，不是原始SPMI SID；本机现有UsbConfig使用index2，但loader仍应核对Version协议。

### 11.5 loader可直接调用的VREG/GPIO接口（精确ABI）

#### 先核对PMIC索引，别把SID当API index

PMIC Version GUID：

`4684800A-2755-4EDC-B443-7F8CEB3239D3`

方法 `+8`：

```c
EFI_STATUS GetPmicInfo(UINT32 DeviceIndex, EFI_PM_DEVICE_INFO_TYPE *Info);
```

没有This参数。已读仓库`EFIPmicVersion.h`：model `0x30=PM8350`，`0x31=PM8350C`，`0x32=PM8350B`；结构为四个UINT32（Model、AllLayerRevision、MetalRevision、SlaveCount）。先确认index1是PM8350、index2是PM8350C，再采用下方数字；若不匹配则停止，不靠SID猜。

#### VREG：只打开PM8350 LDO2，先不改电压

VREG GUID：

`22D38D3D-E8B6-4F8F-9C26-BCEB07D6CB68`

安装证据：PMIC `1734/1738` 将GUID `2B0A8` 与表 `2B510` 配对。

| 表偏移 | RVA | 已核对行为 |
|---:|---:|---|
| +08 | 1BE0 | Control(DeviceIndex, VregId, Enable)，BOOLEAN低8位 |
| +10 | 1C80 | 设置level入口，将第三参数乘1000后进入底层；本版入口单位为mV |
| +18 | 1C8C | 查询level入口；保留底层返回值，不能套用别版本结构 |
| +20 | 1D00 | 另一regulator控制入口，本节不使用 |
| +30 | 1D4C | 综合状态查询，本节不依赖猜测结构布局 |

LDO编码硬证据：

```asm
1C00 CMP W1,#0x35
1C08 SUB W1,W1,#0x22            ; LDO1编码22 ->底层index0
1C0C AND W2,W2,#0xFF
1C10 MOV W3,#1                 ; 使能后执行ready检查
1C14 BL FE50 ->F2CC
```

所以 **LDO2为 `VregId=0x23`，不是1/2/0x4100**。最小调用：

```c
typedef EFI_STATUS (EFIAPI *PM_VREG_CONTROL)(UINT32 Dev, UINT32 Id, BOOLEAN On);
// Vreg由LocateProtocol取得；以下不是protocol->Control(Vreg,...)
Status = ((PM_VREG_CONTROL)*(UINTN *)((UINT8 *)Vreg + 0x08))(1, 0x23, TRUE);
```

`F2CC` 根据该LDO的实际寄存器配置对EN_CTL bit7写0x80，随后检查enable/ready；轮询上限160次、每次25us。**这条调用不是RPMh持久vote**，它直接进入PMIC寄存器驱动，后续RPMh/NPA请求可能再次覆盖。也会受当前SPMI访问权限和异常跳过办法影响。

最小诊断先保留原电压，只改enable；先核对该rail现有电压配置确在器件允许范围。**不要仅因某读失败被伪造成0就改VSET。** 若确需恢复电压，本版`+10`第三参数3072表示3.072V，但应另做单变量测试，确认对象和电压范围后才执行，不与初次enable诊断捆绑。

该操作不应顺带关闭/重设共享S10 rail；它还供应其他外设。S10=1.8V是否真实存在需另外读回/测量，不能由LDO2打开推定。

#### GPIO7：先读现状，再决定是否仅使能或重配

GPIO方法都没有This参数，通常为：

```c
typedef EFI_STATUS (EFIAPI *PM_GPIO_SET)(UINT32 Dev, UINT32 Gpio, UINT32 Value);
```

本版已核对的方法与实际写位：

| 偏移 | 参数示例（Dev=2,Gpio=6） | 行为 |
|---:|---|---|
| +08 | `(2,6,1)` | EN_CTL 46 bit7=1；**不是输出高** |
| +10 | `(2,6,1)` | MODE_CTL 40 bits[1:0]=1；PMIC5数字输出模式 |
| +40 | `(2,6,1)` | VIN_CTL 41 bits[2:0]=1；与DT power-source=1相符 |
| +48 | `(2,6,0)` | OUT_BUF 45 bits[5:4]=0（CMOS类配置，保留其余位） |
| +50 | `(2,6,1)` | OUT_SRC 44 bit7=1（invert），不是整个源寄存器写0x80 |
| +58 | `(2,6,k)` | OUT_BUF 45 bits[1:0]驱动强度；本版k=0/1/2对应raw1/2/3，勿把DT数值直接等同API枚举 |
| +60 | `(2,6,0)` | OUT_SRC 44 bits[3:0]=0；选择source0 |
| +68 | `(2,6,status_ptr)` | 状态查询，第三参数为指针，**不适用上述PM_GPIO_SET原型** |

MODE、VIN、OUT_SRC、OUT_BUF、EN地址由本文件`2BA00`寄存器layout逐一核对。PMIC5 source0配合invert=1用于软件驱动高；该电气含义还应结合有效读回/板上电平验证，不把寄存器位等同于外接reset一定已高。

**最小先做 `(GPIO+08)(2,6,1)` 并读回。** 若MODE/VIN/source/output已经正确，无需重配。若确认配置丢失，单独一轮按以下顺序恢复：禁用GPIO(+08,0) → VIN1 → CMOS输出buffer → source0 → invert1 → MODE输出1 → 再使能GPIO(+08,1)。保留合适的原驱动强度；若需改变，先按电气规范选择，不凭DT字符串猜电流。每步检查返回及异常计数，任一步失败停止。

这组配置会实际改变引脚并可能复位repeater，不是只读操作；只用于已确认接线的GPIO7。最终在rail稳定后留足芯片恢复时间，再重试一次I2C写/读回，不重跑整个USB或全局QUP reset。

### 11.6 NPA层的优先验证：看client请求能否实际拉起rail

若希望保留正常软件投票关系，可让loader另外持有一个唯一名称的required client，复现本驱动正常初始化：

```c
typedef EFI_STATUS (EFIAPI *NPA_CREATE)(
  CONST CHAR8 *Resource, CONST CHAR8 *Name, UINT32 Type,
  UINT32 Attr, VOID *Ref, VOID **Client);
typedef EFI_STATUS (EFIAPI *NPA_REQUEST)(VOID *Client, UINT32 State);

// LocateProtocol(79D6C870-725E-489E-A0A1-27E7A5D0CB35, ...)
Create = *(NPA_CREATE *)((UINT8 *)Npa + 0x10);
Issue  = *(NPA_REQUEST *)((UINT8 *)Npa + 0x28);
Create("/pmic/client/usb_hs1", "thor_usb_probe_hs", 0x40, 0, NULL, &Hs);
if (Hs != NULL) Issue(Hs, 2);
// 如需完全复现8B00/8B18，再独立创建usb_ss1 client并请求2。
```

持有handle，不立即销毁或发0。前后对比LDO2 EN_CTL/STATUS及GPIO配置；NPA函数返回0本身不算成功。如果NPA请求无变化，而VREG使能使LDO2就绪且I2C恢复，才支持“USB client资源依赖/票没有覆盖repeater rail”的方向。

**不要直接Create("ldob2",...)就请求3072。** `ldob2`是RPMh cmd-db资源名，未证明是可直接使用的NPA scalar节点；不同层的state/单位不同，盲投会写错语义。

### 11.7 SPMI v7观察者通道：只读确认LDO2开关与GPIO配置

这是备选取证法。**读PMIC仍需写observer CMD寄存器来发读事务，不是全程只有CPU LDR。** 不使用RW写PMIC通道，不改arbiter所有权/使能配置。不因为HLOS权限问题就扩大fake-DONE范围。

先用板级信息给出待查PPID：

| 对象 | SID/外设 | 预期PMIC地址 | PPID |
|---|---|---|---|
| PM8350 LDO2 | SID1、外设41 | LDO1=4000、步长100，因此LDO2=4100（应由TYPE/APID表/配置再次确认） | `0x141` |
| PM8350C GPIO7 | SID2、外设8E | GPIO1=8800、index6，因此8E00 | `0x28E` |

**APID不等于SID、外设号或PPID。必须查表，不能沿用历史APID218。**

SPMIDxe证据：`30C8` 建立 `R+2000`，`30D0..30F8` 每项取word，以`>>8`取peripheral、`UBFX #16,#4`取SID；另外`2EB8`只对`word & 0xFFF00`非零项操作。因此：

```c
word = MmioRead32(0x0C400000 + 0x2000 + 4 * apid);
sid  = (word >> 16) & 0x0f;
per  = (word >>  8) & 0xff;
ppid = (word >>  8) & 0xfff;
// LDO2: ppid==0x141；GPIO7: ppid==0x28e
```

记录匹配项完整word及APID。**不添加一个未经本版代码支持的“bit31必须为1”条件。** 多个APID匹配时不能随便拿第一个做写通道；observer读仍需符合当前EE的权限。扫描必须有限，先按当前controller实际channel count（驱动的硬件描述配置）作为上限；若loader尚未取得该值，可只做0..0x3FF的有界诊断扫描，不能据此宣称覆盖所有未来版本，亦不能对不可访问映射表强行扫读。

本机常用controller `R=0x0C400000`；**下面还需要实际HLOS EE编号**，不要将priority或PMIC SID代进去。按照本版`3714`读事务分支：

```text
O = R + 0x40000 + EE*0x8000 + APID*0x20
CMD    = O+0x00
STATUS = O+0x08
RD0    = O+0x18
RD1    = O+0x1C
```

EE0是一个待现场确认的选择，不是静态保证所有HLOS环境都为0。读命令（EXTENDED_READL、最多8字节）：

```c
cmd = (1u << 27) | (priority << 26)
    | ((pmic_addr & 0xff) << 4) | (len - 1);
```

- 1字节读LDO2 EN_CTL（4146）且priority0：CMD值 `0x08000460`。
- 1字节读LDO2 STATUS1（4108）：`0x08000080`。
- 读取PMIC寄存器只用匹配了SID/periph的APID加低地址，不把4146整个塞进CMD低位。
- 发命令前检查STATUS可用；驱动要求旧DONE(bit0)已成立。不要对一个已有活跃事务的observer窗口抢占。
- 写CMD后用独立计数/architectural counter做有限等待（参考本版1000次1us预算），读STATUS：bit0 DONE，bit1/2/3为失败/丢弃/拒绝类错误，任一错误停止；RD0的低字节才是len1数据。
- 一条MMIO若本身永不完成，外层超时无法救场。对未验证observer窗口也需前后检查点及异常记录。

LDO2重点读回：

```text
SID1:4104/4105  TYPE/SUBTYPE，先确认是预期regulator外设
SID1:4108      STATUS1，PMIC5 VREG_READY通常为bit7
SID1:4146      EN_CTL，软件使能bit7
```

本版VREG通用代码`F4BC`读取enable并右移7，`F550`读取status；使能成功路径还等待ready。追加复核`F604..F644`：ready掩码默认0x80，某类资源还要求0x81（bit7和bit0同时成立），取决于资源配置。因此记录完整STATUS1，不能只看bit7就对所有subtype宣称ready。**EN_CTL.bit7=1是软件请求，不等于电压必达；ready=1也不替代实际板上电压测量。** 如果TYPE、读事务返回或地址配置不匹配，不解释为“rail关闭”。

GPIO7重点读回：

```text
SID2:8E08      STATUS1（有效性/输入状态解释以PMIC5定义为准）
SID2:8E40      MODE_CTL &3
SID2:8E41      VIN_CTL &7
SID2:8E44      OUT_SRC低4位及invert bit7
SID2:8E45      OUT_BUF配置/驱动强度
SID2:8E46      EN_CTL bit7
```

输出值不能仅由EN_CTL=80推断。若原配置source0/invert0、输出模式，那么最终可能仍是低电平；这正是enable-toggle没有覆盖的条件。

**异常跳过的证据污染必须处理**：给这轮observer探针单独记录abort次数和FAR；发生过异常的样本标为INVALID，不能把fake STATUS=1或fake data=0当真实测量。即使API返回EFI_SUCCESS，只要该轮出现SPMI跳过，就不能据此宣布开电/解复位成功。

### 11.8 建议执行顺序与可判定结果

1. 只读核对PMIC Version、APID映射、LDO2 EN/READY、GPIO7 MODE/VIN/SRC/EN，记录无异常的原始数据。
2. 在loader内持有usb_hs1 required state2，必要时另外复现ss1 state2；读回相同对象，观察是否有变化。
3. 若LDO2确为off且对象/电压配置已核对，单独调用VREG `(Dev1, Id23, TRUE)`，保留所有返回/异常证据，再读EN/READY。
4. 独立核对GPIO7，优先仅enable；确实配置丢失才按11.5恢复输出，等待芯片电源/复位恢复后重试0x4F实际I2C事务及06/07/08读回。
5. 同时继续原先HandleEvent阶段探针。只有完成CoreInit/event buffer/EP0后再看GEVNTCOUNT、USB2总线reset和PC枚举，才有完整判据。

结果解释：

- NPA打开后LDOB2/ACK恢复：支持投票生命周期/初始化覆盖问题。
- NPA不变、直接VREG后LDOB2/ACK恢复：支持NPA依赖/BSP缺失或后端请求无效；仍需证明哪个软件节点应长期持有该rail。
- EN/READY已正常，GPIO配置恢复后ACK恢复：支持reset方向/source/使能问题，而不是断电。
- 有效读回显示rail和reset正常但仍失败：继续核查I2C模式/时序、地址、PHY/控制器，不继续盲目提高电压。
- 物理链路改善但HandleEvent仍挂：保留原CPU/页表/SPMI取证线，不能将两个问题强合成一个。

新增证据文件：`usb-handleevent-gpt-power-evidence.txt`、`gpt-verify-usb-power.py`。本节1210个关键指令字、GUID、方法表、GPIO寄存器layout和CMD算术已对输入文件核验；没有执行上述loader或MMIO操作。
