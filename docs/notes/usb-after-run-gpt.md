# thor：XNU运行期间/返回后的USB事件消费与最小恢复

## 结论先行

**不是只靠timer/IRQ。正常硬件事件消费直接发生在同步调用链：**

```text
UsbDevice.HandleEvent (+18, RVA1728)
  177C -> Usbfn.EventHandler (+48, RVA2E78)
    软件消息队列为空时：2F3C ->63C0
      已启动且连接有效：643C ->4ED0
        4F08 ->A3D4：读GEVNTCOUNT
        4F28 ->A4CC：取一个事件、推进环形读指针、向GEVNTCOUNT确认4/12字节
        分派事件，必要时加入ctx+1B8软件消息队列
```

**这两个镜像没有发现用于正常event-buffer消费的周期timer或HardwareInterrupt ISR注册。** 唯一已识别的事件注册是Usbfn的EBS通知：`CreateEventEx(EVT_NOTIFY_SIGNAL=200, TPL_CALLBACK=8, ...)`，不是timer，没有周期。正常poll路径按调用线程当前TPL运行，没有在这条入口把TPL提升到8/31。

**只屏蔽core0 IRQ、关闭ICC_IGRPEN1_EL1，不会让上述LDR/事件解析/减计数必须等中断才能运行。** 若`HandleEvent`确实继续调用并走到`643C`，它仍能消费硬件事件；`GEVNTSIZ=80001000`的INTMASK本来就表明此驱动选择了polling。GIC被内核改写不能单独解释“USB消费者是timer，所以停了”。但如果实际poll停顿、队列/连接/RUN_STOP门限阻止进入，或内核改变了USB DMA相关状态，就可能失去进展。

**确有不能靠恢复IRQ自行救回的overflow路径：** hardware device event type11会到`50E8 ->511C ASSERT ->5120 B .`。同一线程若仍持续打印heartbeat、`HandleEvent`也持续返回，就不符合已经卡在这个固定自环的情形。

**最小恢复优先继续完整的公开HandleEvent/应用分派，不是直接盲排私有函数。** 若需有损重新枚举，本版`StartEx(+48)`内部已先调用Usbfn.StopController；显式UsbDevice.Stop为`+30`，但有生命周期限制及停止路径可能不返回的风险。详见第6节。

---

## 1. 已接受的新运行证据与本次范围

按用户提供、相机确认的运行结果，**之前首次HandleEvent挂死已解决**：apps SMMU SID0同时命中两个有效SMR；即使CB的SCTLR.M=0，重复stream match仍在首次EP0 DMA触发冲突。loader去重后已枚举、上传2.36GB ramdisk（约25MB/s），并启动XNU至userland。

这些是用户实测，不是本次静态分析的设备操作。此前ChargerPort/页表/电源等候选不能继续当作那个已解决问题的根因；本次不重开供电调查。

新故障是kernel运行期间及返回后控制请求/bulk OUT失去进展。Windows仍列出设备、`conn=1`、最后写过一次SETUP StartTransfer，都不足以证明当前DMA/event消费者正常。

只读输入：

| 文件（项目Binaries/thor/QcomPkg/Drivers下） | 字节 | SHA256 |
|---|---:|---|
| UsbfnDwc3Dxe/UsbfnDwc3Dxe.efi | 98304 | `696a6a9065fec31529034eb437f1e641e86fd6c2c07b462e8610329d4dd0acc1` |
| UsbDeviceDxe/UsbDeviceDxe.efi | 53248 | `3a084916036e73632e1ca014ae3ce67b68e2a0e7a38464fa705d06aca1289f83` |

未另说明时，RVA、协议/结构偏移及汇编立即数均按十六进制；叙述中的容量和节点数按十进制。RVA来自指定的两个反汇编文件，并重新对照原EFI字节和PE section映射验证。**运行地址=该模块实际加载基址+RVA**，不是固定物理地址。运行时trampoline不在本次原文件快照内。

本次没有读取当前修改后的loader.c，关于NOTE_SECONDS=24、DAIF、GIC与kernel交接顺序采用用户陈述；不假定24秒后每次heartbeat都实际调用到了Usbfn。

## 2. 正常消费链及其门限

### 2.1 UsbDevice.HandleEvent直接调用Usbfn

```asm
UsbDevice:
176C LDR X0,[global_Usbfn]       ; EFI_USBFN_IO_PROTOCOL*
1778 LDR X9,[X0,#48]
177C BLR X9                    ; 进入Usbfn 2E78
1780 ...
1788 LDUR W0,[message]
178C CBZ W0,1870               ; 没有消息则直接返回
1798 BL 21FC                   ; 非零消息进入上层USB设备状态机
```

公开协议方法都不是同一种ABI：这里UsbDevice.HandleEvent没有This，而下层Usbfn.EventHandler有This。

### 2.2 软件消息队列优先；空队列才接触硬件

Usbfn实例完整上下文记作`ctx`；`EFI_USBFN_IO_PROTOCOL* = ctx+8`，signature为`0x66627375`。不能把protocol指针原样传给内部`4ED0`。

```asm
2F1C ADD X23,X19,#1B8           ; ctx+1B8 已完成消息链表
2F24 BL CA40                   ; IsListEmpty
2F2C B.EQ 2F5C                 ; 非空：先取一个现成消息
...
2F38 MOV X0,X19
2F3C BL 63C0                   ; 空：同步处理连接及一个硬件事件
2F4C STR W8,[message]           ; 这条分支仍返回NoEvent
2F50 STR XZR,[payload_size]
...
2F5C ... BL C9F8               ; 非空分支取队首
304C BL CA90                   ; 移除已交付消息
3050 ADD X0,X19,#1C8
3058 BL C960                   ; 回收到空闲消息池
```

**不要第一次返回NoEvent就停止“恢复性poll”循环。** `63C0/4ED0`可能刚刚产生了软件消息，但这一轮仍返回NoEvent；下一次调用才交付。相反，若已有软件消息，当前调用不读GEVNTCOUNT，要先交付它们才进入下一次硬件服务。

### 2.3 63C0的条件

| 检查 | RVA/字段 | 不满足的结果 |
|---|---|---|
| USB已enabled | `63D8`读ctx+180 | disabled则不读事件 |
| 已连接/初始化 | ctx+181；正常分支还调用Config+30查询连接 | 初次attach走61E0初始化；detach走停止路径 |
| RUN_STOP=1 | `640C`读DCTL，`6410 TBZ bit31` | 为0则不调用4ED0 |
| 以上满足 | `643C BL 4ED0` | 同步消费 |

Config+90非零的特例只跳过普通连接查询，**仍会走6400的RUN_STOP检查并调用4ED0**，不是改成timer消费。

因此`conn=1`不是充分判据：还要看`ctx+180/+181`、DCTL.RUN_STOP、队列是否不断被优先消费，以及计数探针是否到达`643C/4F08`。

## 3. 实际GEVNTCOUNT读、事件取出和消息入队

### 3.1 高层服务4ED0：通常每次一个事件，不是一次排空整个4KB

```asm
4EF0 ADD X20,X0,#1F0            ; DWC core数据结构
4EF4 MOV X19,X0                 ; ctx
4EF8 MOV W1,#FD                 ; 特殊选择符，buffer index0
4F08 BL A3D4                   ; 读取pending event数
4F14 CBZ W8,4FC8                ; 无事件则返回
4F28 BL A4CC                   ; 仅取一个事件
4F30 LDR W21,[event]
...                            ; 分派
4FC8 ... RET
```

主要直接调用者：

- 正常poll：`63C0:643C`。
- 同步停止/断开辅助函数`4B00`：`4BB0/4C3C/4CD0/4D70`。其调用者为`61E0:622C`。
- 没发现以4ED0为回调的周期timer/ISR注册。

### 3.2 A3D4：读COUNT并换算为4字节单位

```asm
A480 MOV W9,#C40C
A484 ADD W0,W8,W9
A488 BL BFCC                   ; MMIO32读取（最终BFF8 LDR W0,[X0]）
A490 UBFX W8,W0,#2,#14
A494 STR W8,[output]
```

buffer0地址就是`0A60C40C`。**GEVNTCOUNT低16位是字节数，不是事件个数**；该helper输出`(COUNT>>2)&3FFF`。它先判断非零，后续A4CC自行决定此次取4还是12字节。

### 3.3 A4CC：读RAM、推进游标、减COUNT

该函数的X0是`ctx+1F0`，不是ctx，也不是Usbfn协议指针。

```asm
A598 LDR X8,[core,#10]          ; event buffer descriptor数组
A5A8 LDR X10,[descriptor,#8]    ; 当前CPU读指针
A5AC LDR W10,[X10]              ; 从event-buffer RAM读一个事件word
A5C4 STR X11,[descriptor,#8]    ; 指针+4
A5D0 CMP end,new_ptr
A5D8 ...                       ; 到尾则回绕到buffer base
```

`(event & F01)==C01`特例额外取8字节，合计12；普通事件为4字节。之后：

```asm
A674 MOV W9,#C40C
A684 BL BFCC
A688 AND W8,W0,#FFFF0000
A690 ORR W1,W8,W24              ; W24=4或12
A694 BL C004                   ; 最终C038 STR W1,[X8]
```

这是按硬件语义**确认已消费字节数、从硬件COUNT减去它们**，不是把COUNT赋成4/12。不能靠“向COUNT写0”来清空事件，更不能只写掉计数而不推进软件读指针，否则硬件/软件游标脱节。

这里RAM事件字直接LDR，未在这一步看到cache invalidate。既有DMA内存属性/一致性约定必须在kernel运行后仍成立；本次不推断它已被破坏，只把它列为COUNT和RAM观测不一致时应检查的对象。

### 3.4 入队实例

普通非EP0 transfer complete：

```text
4ED0:4F94 ->58C8
  生成完成结果，取得软件消息节点
  5B34 ADD X0,ctx,#1B8
  5B38 MOV X1,node
  5B3C BL C960                 ; InsertTailList
```

连接等消息通过`20E4`；reset/速度等还有`21B4/2290`类消息封装。它们也由同步分派到达，不需要timer替它们入队。

软件空闲池`ctx+1C8`在`1740..1774`循环正常分配**5个、每个0x38（56）字节的节点**，不是1024个软件消息槽；分配失败时实际可能更少。公开EventHandler交付后会回收节点。

这就是不应直接循环调用4ED0“排空1024个”的原因之一：产生软件消息而不交付回收，可能耗尽5个节点并进入ASSERT。正常公开接口会交替完成硬件处理、消息交付及节点回收。

## 4. Timer、TPL、GIC与INTMASK

### 4.1 两个镜像中实际发现的事件注册

Usbfn创建通知事件：

```asm
1A18 ADRP X2,1000
1A24 ADD X2,X2,#C14             ; callback1C14
1A28 ADD X4,X4,#38              ; group16038
1A2C MOV W0,#200                ; EVT_NOTIFY_SIGNAL
1A30 MOV W1,#8                  ; TPL_CALLBACK
1A34 LDR X8,[gBS,#170]          ; CreateEventEx，注意不是+178
1A38 ADD X5,X3,#C8              ; 保存event handle
1A3C BLR X8
```

`16038`内容为EBS GUID `27ABF055-B1B8-4C26-8048-748F37BAA2DF`。回调`1C14`在EBS时停止/释放资源，不是正常USB poll。

审计Boot Services来源及全部靠近BLR的`+50/+58/+170`方法加载：

- 未发现这两个镜像调用`gBS.CreateEvent(+50)`建立EVT_TIMER事件。
- 未发现`gBS.SetTimer(+58)`。
- 唯一识别的CreateEventEx是上述EBS，Type没有EVT_TIMER。
- 未发现正常event-buffer消费由HardwareInterrupt.RegisterInterruptSource注册为ISR的路径。另按仓库`EmbeddedPkg/Include/Protocol/HardwareInterrupt{,2}.h`的宏定义，扫描GUID `2890B3EA-053D-1643-AD0C-D64808DA3FF1`及`32898322-2DA1-474A-BAAA-F3F7CF569470`，两镜像均不含这些GUID字节。
- UsbDevice中某些`protocol+50`调用是Usbfn.Transfer，不能误当gBS.CreateEvent；已按指针来源区分。

结论范围是本次两个镜像及其已解析调用：不能据此排除loader/其他模块另外用timer来调用公开HandleEvent；但**即使存在外层timer，内部并不要求timer才能消费**，主动调用同一接口就能走这条链。

**正常消费的timer TPL/period：不适用，没有找到这样的timer。EBS TPL=8不是poll TPL，且没有周期。**

### 4.2 GEVNTSIZ的mask是有意的poll配置

```asm
CoreInit:
3D4C MOV W3,#1000               ; 4096字节
3D50 MOV W4,WZR                 ; 不请求硬件中断
3D58 BL 8C78

8C78:
8D84 ORR W9,W20,#80000000
8D88 TST W21,#FF
8D90 CSEL W1,W9,W20,EQ
8D9C BL C004                   ; 写GEVNTSIZ
```

所以`80001000`符合原始驱动自身配置。bit31 INTMASK屏蔽的是USB事件中断，不是禁止向RAM写事件，也不禁止CPU读COUNT/确认事件。

`msr daifset,#F`和`ICC_IGRPEN1_EL1=0`不直接阻止core0执行上述同步代码；在kernel仍拥有GIC时，不应仅为USB而强行恢复整个GIC distributor或打开所有IRQ。

IRQ屏蔽可能使loader依赖的外层timer、调度、其他通知停止；kernel重写GIC也可能令“恢复CPU接口”不足以恢复这些中断。这些是**间接影响**，不能代替“正常USB排空其实是同步”的事实。正常设备事件的这段COUNT/RAM消费不以timer tick为条件。

## 5. 数十秒不消费、overflow，以及最后的0x506

### 5.1 容量与时间不能直接画等号

4096字节最多容纳1024个普通4字节事件；包含12字节特例时可容纳事件数更少。若停止消费而硬件持续产生日志，会存在积满/丢失事件的风险；恢复IRQ不会自动补回已经丢的完成事件。

但“IRQ关闭24秒以上”不等于“一定产生了1024个事件”。本版CoreInit在`3CB0/3CB8`将DEVTEN写成`1277`；事件速率取决于该配置、endpoint命令和总线状态，不可直接按每个USB帧必有一个event计算。需要COUNT、实际event words和消费者计数。

### 5.2 明确的overflow处理会停死

A4CC识别device event type11时：

```asm
A71C AND W8,W8,#F00
A720 CMP W8,#B00
...
A734 ... "EVENT BUFFER OVERFLOW!! Some events may have been dropped"
A7C4 BL 893C                   ; dump相关寄存器
```

返回高层后，`4FE8 UBFX #8,#4`经`11370`跳表，index11的目标为`50E8`：

```asm
5104 BL C044                   ; log
511C BL C144                   ; ASSERT
5120 B 5120                    ; 即使ASSERT函数返回也停死
```

**不会仅等待IRQ回来就恢复。** 不过DEVTEN对特定event的使能、硬件版本是否上报overflow等尚未实测，不能保证所有积满都会出现这个事件。丢事件也可能只表现为软件等待永不再到来的transfer completion。

若同一core0线程仍heartbeat且HandleEvent可返回，不支持它已经停在5120；若heartbeat只在调用前打印而没有返回计数，则仍需区分。不要先用跳过overflow ASSERT来掩盖已失真的队列状态。

### 5.3 最后一笔DEPCMD0=506不能单独定位故障

`506`是StartTransfer操作的提交值（含CMDACT/命令完成通知控制位），其写入不是“SETUP已经收到了”的证据。SETUP TRB通常正是在等待下一次8字节请求。

应另读DEPCMD0确认CMDACT(bit10)是否清除，并比较TRB HWO/结果、GEVNTCOUNT及事件RAM是否改变：

- COUNT>0而未进4ED0：消费门限/调用频率问题。
- 进入A4CC且COUNT减少：同步排空已运行，转查上层消息/EP0状态与bulk重新挂接。
- COUNT=0且新SETUP确实到达却没有DMA痕迹：先查USB DMA/stream映射及缓冲区是否仍有效；不是“没有timer所以没有poll”。
- CMD持续CMDACT=1：查命令是否完成及返回状态，不能从最后一笔写值推导它已成功。

Windows设备列表可能保留枚举缓存；`????????????`更能说明当前控制请求失败，不能说明固件事件buffer究竟在哪一层停止。

## 6. 最小loader侧恢复：优先级与精确接口

### 6.1 首选：持续调用原公开接口，处理消息，而不是找timer kick

QCOM USB Device GUID：

`D9D9CE48-44B8-4F49-8E3E-2A3B927DC6C1`

本版实例静态表`B0F8`：

| 偏移 | 方法 | UsbDevice RVA | ABI |
|---:|---|---:|---|
| +18 | HandleEvent | 1728 | `(Event*, DataSize*, EventData*)`，无This |
| +30 | Stop | 1B50 | `(void)`，无This |
| +48 | StartEx | 1CE8 | `(USB_DEVICE_DESCRIPTOR_SET*)`，无This |

初步恢复可以完全不动GIC和私有函数：在允许执行loader USB代码的环境里重新连续调用`usb_poll_command()`/完整USB事件分派，使用有界时间预算记录进展。若使用协议直接实现：

```c
// 每轮重设Size；Dispatch必须保留loader原来的control/bulk/fastboot处理。
for (unsigned n = 0; n != bounded_poll_budget; ++n) {
    USB_DEVICE_EVENT event;
    USB_DEVICE_EVENT_DATA data;
    UINTN size = sizeof(data);
    EFI_STATUS st = UsbDevice->HandleEvent(&event, &size, &data);
    if (EFI_ERROR(st)) { record_error(st); break; }
    DispatchAsBefore(event, size, &data);
    // 不因为第一次NoEvent就退出；本轮可能刚从硬件生成软件消息。
}
```

预算同时受独立计数器时间限制；不能把上例当成忽略错误/消息的空调用循环。若当前尚无bulk OUT接收缓冲，应由正常应用状态机重新提交接收，而不是假定一次HandleEvent会自动重挂所有fastboot传输。

**恢复IRQ不是调用该同步消费者的前置条件**；但若其他UEFI服务在当前交接状态不可安全调用，仍要先恢复loader自己的执行环境，不能在kernel改写共享状态的同时无约束重入。

### 6.2 私有4ED0只适合作单步诊断，不是必要恢复API

在精确匹配本镜像的情况下：

```c
// 必须验证Usbfn协议及signature，不能拿UsbDevice协议减8。
ctx = (UINT8 *)UsbfnIo - 8;
// 内部函数只使用X0=ctx；不要把其返回寄存器当成稳定EFI_STATUS。
((void (*)(void *))(UsbfnImageBase + 0x4ED0))(ctx);
```

它只消费一个硬件事件，绕过enabled/connected/RUN_STOP等检查；下一步仍需公开HandleEvent交付软件消息、处理控制传输并回收节点。**不能对它做1024次裸循环**：可能耗尽只有5个节点的软件池，且丢掉上层必需的状态更新。

不要直接调用A4CC并丢弃输出：它在返回前已经确认了硬件事件，事件若不被正常分派就永久丢失。不要只清COUNT或只把软件游标归零。

既然正常HandleEvent本就调用4ED0，除非为了区别“入口门限没有到达”和“硬件没事件”，通常没有直接调用的收益。

### 6.3 有损重新初始化：StartEx已包含下层Stop

本镜像StartEx的关键链：

```text
UsbDevice StartEx(+48) ->1CE8
  1D14 调 Usbfn+78 StopController
    3308 ->337C ->609C
      609C清ctx+180（enabled=0）
      如ctx+181原为1：61E0(ctx,0) ->4B00停止硬件
      清/回收软件消息与传输队列，清ctx+181
  1D24 调 Usbfn+70 StartController ->3300（直接返回success）
  1D4C 重建描述符副本
  1D5C 初始化上层USB状态机
  1D7C 调 Usbfn+90 ConfigureEnableEndpointsEx ->2580
    25E0 ->609C清理
    260C ->6080，重新置ctx+180=1
  后续HandleEvent ->首次连接/CoreInit ->新事件buffer配置、EP0 SETUP、RUN_STOP
```

因此一次性诊断恢复可优先用**持久保存的原始descriptor set再次StartEx**，然后持续HandleEvent/正常应用状态机，等待host重新枚举并重新提交bulk OUT。不要只调用Usbfn.StartController(+70)：本版它是success stub，不会完成硬件重启。

恢复会丢弃在途transfer和原fastboot事务；loader必须重置自身协议/接收状态。描述符、transfer buffer和USB状态内存必须没有被kernel覆盖。StartEx重建描述符副本，重复调用不是经过验证的无限次热重启接口，不能忽略旧副本的生命周期/潜在泄漏。

显式UsbDevice.Stop(+30)确实会在`1B70`调用下层StopController并清理上层资源，随后也可从本版loader初始化流程重新建立USB状态。但仓库`EFIUsbDevice.h`的Stop契约明确说“调用后不再访问该协议”；因此**Stop→沿用旧接口直接StartEx不是可移植保证**。若要做本版一次性Stop/重新初始化测试，先保留原始输入描述符，走loader的完整初始化/重新获取协议入口，不保留已释放的内部描述符/完成消息指针。

**StartEx不是无条件救回保证：**

- `4B00:4BAC..4BE8`对EP0内部状态有无固定次数的排空等待；
- `4B00:4D6C..4DA4`会在COUNT持续非零时继续处理；若遇overflow事件仍可能进入5120；
- 两者都不靠恢复IRQ强行跳出；已损坏的队列/硬件状态会令Stop或StartEx内部停住；
- `Usbfn.StopController:337C`调用609C后`3380 MOV X0,XZR`，返回success本身不能证明整个硬件恢复。

建议给Stop/StartEx内部同样留前后检查点。若停止过程没有进展，不能只在外层加一个timeout就宣称能中断当前同步函数；需要另行设计控制器复位及完整软件重建，本次不提供丢事件/伪造成功式绕过。

另外StartEx的已解析路径不重新执行UsbConfig的HAL IOMMU attach（那在Usbfn DriverBinding初始化`19E4`），因此不应为了这个恢复去反复Disconnect/Connect整个驱动；那会重新触及已解决的SMR重复绑定风险。恢复后仍核对USB SID0唯一有效匹配与预期DMA通路。

## 7. 最小取证矩阵：先区别“没poll”与“没DMA”

在kernel启动前、NOTE_SECONDS屏蔽前后、kernel返回后，记录同一组值，不执行额外硬件改写：

1. 每次进入/返回UsbDevice`177C/1780`的计数；Usbfn`2F3C`、`643C`、`4F08/4F28`计数。heartbeat不替代这些计数。
2. ctx+180/+181、ctx+1B8队列是否为空、ctx+1C8剩余节点，DCTL/DSTS。
3. `GEVNTADRLO/HI @C400/C404`、`GEVNTSIZ @C408`、`GEVNTCOUNT @C40C`、`DEVTEN @C708`的完整32位值。
4. CPU的event buffer base（ctx+608）、size（ctx+610）；core event descriptor数组`*(ctx+200)`的第0项base/cursor/size（+0/+8/+10）。比较kernel前后是否一致以及RAM是否仍可见。
5. EP0 SETUP TRB地址/内容、HWO、DEPCMD0的提交后读回，pending命令返回状态；保留同一次主机请求的时序。
6. apps SMMU当前SID0有效匹配数及global fault状态；只核查kernel前后是否保持已成功的状态，不因故障表现再次盲改所有stream。
7. USB driver代码、ctx、描述符、event buffer及TRB页均应位于kernel不重用的保留内存；核对实际内存所有权与DMA属性，而非凭2.36GB上传成功推定kernel之后也不动这些页。

| 观测 | 优先解释/动作 |
|---|---|
| HandleEvent入口计数不增加 | 修复loader实际poll覆盖范围，尤其24秒之后；不是注册一个新的USB IRQ |
| 入口增加，643C不增加 | 查空队列条件、enabled/connected、RUN_STOP；软件队列交付是否及时 |
| 643C增加，COUNT>0且不减 | 查A3D4/A4CC返回、MMIO/有效指针/内存；不能归因timer未触发 |
| COUNT减少、软件消息交付正常 | USB事件泵在工作，查上层EP0描述符响应/传输完成处理及bulk OUT重挂 |
| 已知新SETUP到达但COUNT一直0 | 查DMA路径/事件buffer地址与可见性/控制器命令；不直接提高IRQ权限 |
| 进入5120 | 已触发固定自环，恢复IRQ无效，需要安全重建；保持现场而非跳过错误继续用旧队列 |

在kernel仍运行另一核时，尽量保持USB的同步poll节奏，而不是在第24秒同时改变多个GIC/CPU执行条件后仅靠host超时报错；如果设计上不能继续服务USB，停用并在返回后按完整重新枚举流程重建，比保留一个“Windows看得到但无人服务”的设备状态更明确。

## 8. 验证与未验证事项

- `gpt-verify-usb-after-run.py`：验证两EFI完整SHA/大小，并把已有反汇编索引中的全部31200个指令字按PE section映射对照原文件。
- 报告关键范围另取1148个指令字；核对直接调用边、protocol表、EBS GUID/type/TPL、overflow跳表与固定自环、buffer mask、5节点循环及HardwareInterrupt/HardwareInterrupt2 GUID不存在的扫描结果。
- 可复查证据：`usb-after-run-gpt-evidence.txt`、`usb-after-run-gpt-verification.json`。
- 未运行设备、未执行MMIO、未改源码/vendor、未生成EFI；仅新增analysis下的报告/验证材料。
- **新故障根因尚未证明。** 没有kernel前后COUNT/游标/SMR与真实调用计数，不能断言已经overflow、kernel破坏了DMA、或StartEx一定恢复；但“事件排空只靠timer/IRQ，所以屏蔽IRQ必然停泵”的解释已被同步调用链排除。
