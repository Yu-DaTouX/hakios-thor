# thor（小米 12S Ultra / SM8475）USB：首次 HandleEvent 挂死 + repeater 不供电的静态分析

本文只做静态逆向（读反汇编 / 读 PE），没有编译、刷机或上机验证。所有 RVA 都等于文件偏移
（这四个 PE32+ 镜像的 `.text` 起始 RVA = 原始偏移 = 0x1000，`.data` 起始 = 0x17000/0xb000 等，
见各节标注）。反汇编用 `llvm-objdump -d --no-show-raw-insn`，在
`E:/IOS/thor-uefi-full/analysis/thor-*.disasm.txt` 里。

---

## 0. 结论（先看这里）

1. **`HandleEvent` 在 UsbDeviceDxe 的 RVA = 0x1728**。协议实例在 `.data` RVA **0xb0f8**，
   由 `gBS->InstallMultipleProtocolInterfaces` 在 **0x2028** 安装，GUID 在 0xb0a8
   = `d9d9ce48-44b8-4f49-8e3e-2a3b927dc6c1`（和 loader 的 `QCOM_USB_DEVICE_GUID` 一致）。
   表内容：`+0x00 Revision=0x10000001, +0x08 Start=0x1520, +0x10 Send=0x169c,
   +0x18 HandleEvent=0x1728, +0x20 AllocXferBuf=0x1a74, +0x28 FreeXferBuf=0x1af8,
   +0x30 Stop=0x1b50, +0x38 AbortXfer=0x1c2c, +0x40 SetEpStall=0x1c88, +0x48 StartEx=0x1ce8`。

2. **首次 HandleEvent 的实际走向**（空事件队列分支，这是刚 StartEx 完的必然状态）：
   `0x1728` → `UsbfnIo->EventHandler` = UsbfnDwc3Dxe **0x2e78** → 队列空 → **0x63c0**
   → `UsbConfig->[+0x30]` = UsbConfigDxe **0x14d0 → 0x61f8**（取连接状态，读的是缓存）
   → 若"已连接且之前未连接"→ **0x61e0(dev,1)**：
   ChargerPort 轮询 **0x6274**（≤100 次 × `gBS->Stall(10000us)`）→ QSCRATCH 上电 **0xe99c**
   （`0x0A6F8810 |= 0x00100000|0x10000000`、`0x0A6F8830 |= 0x01000000`）
   → DWC3 核心初始化 **0x3868 (UsbfnDwcCoreInitImpl)** → 读 **DCTL(0x0A60C704)** 并置 RUN_STOP。
   若队列非空则走 0x2f5c 出队，返回消息给 UsbDeviceDxe 的 **0x21fc (DevSmProcessEvent)**。

3. **本轮追加问题的答案（repeater / eUSB2 PHY 的供电与复位）**：
   - **DWC3 基址 0xA600000 是 UsbConfigDxe 里写死的**（`0x889c: mov w9,#0xa600000`，存进
     它自己的端口 ops `+0x88`）。DWC3 驱动不自己解析 DT：binding start 时调
     `UsbConfig->+0x08`（=0x2dd0，`(coreNum, &base)`）拿基址存进 `dev+0x1e0`，并把
     `base+0xF8800` 存进 `dev+0x1e8`（QSCRATCH）；之后所有寄存器访问都是
     `dev+0x1e0 + 固定偏移`（DCTL=+0xC704、QSCRATCH=+0xF8800/0xA6F8810/+0xA6F8830）。
     DWC3 的 "core 号" 来自 `UsbConfig+0x88`（dword，模板里是 0 → 你日志的 `CoreNum : 0`），
     而 `0xe99c` 只有 core==0 才动 QSCRATCH，所以那条上电位序列在你们机器上会被执行。
   - **repeater 的供电靠 NPA 投票 `/pmic/client/usb_hs1` 与 `/pmic/client/usb_ss1`**，
     全在 UsbConfigDxe 里：建客户端 0x9d60/0x9d7c（→ 0xa728，NPA 协议 `+0x10`），
     **开 = 请求 state 2**（0x8b00/0x8b18，另见 0x9de0 在 EUD 判断后对 hs1 投 2），
     **关 = 请求 state 0**（0x7c24/0x7c4c），请求走 NPA 协议 `+0x28`（0x7fd0 → 0xdb78）。
     **DriverEntry（0x3b70→0x3c18）先投 0（关）**，之后只有端口 ops 路径才会投 2。
   - **repeater 复位 = PMIC GPIO 协议**（GUID `4bc5c54b-a44c-8835-d1bc-d29cc2025d4a`，
     函数表 `+0x08`），`usb_shared_repeater_reset`（**0xe358**）依次调用
     `fn(2, 6, 0)` → `gBS->Stall(200us)` → `fn(2, 6, 1)`；`(2,6)` = PMIC2（PM8350C）
     第 6 号 GPIO，在 Linux DT 里就是 `reset-gpio = <&pm8350c_gpios 7 ...>`（DT 里 GPIO 从 1 编号）。
   - **repeater 的寄存器初始化**在 **0xe4e8..0xe620**：把 RVA **0x16547** 的 17 组
     `(reg,data)` 逐条 I2C 写下去，末尾再写 `reg 0x00 = 0xF1/0xF5/0xFB`（按 mode），
     然后用 **0xe624** 回读校验。I2C 写入口是 **0xe968 → 0x10570**（I2C 库，超时 0x9C4）。
     写失败打印的是打包值 `(reg<<16)|data`，所以日志里的 `393280` = **reg 0x39, data 0x80**
     （不在上面 17 组表里 → 属于后续 tune/mode 写），**即 repeater 当时没有 ACK**。
   - **eUSB2 PHY 初始化在 0xdc70**，直接写 `0x088E3050/0x088E3054/…/0x088E3094` 等寄存器，
     成功打印 `ssusb_phy_init_success lane: %d`（字符串 0x162db）。所以你日志里
     `usb_phy_init_success lane: 1` 说明 **eUSB2 PHY 侧确实跑到了**，问题更可能在
     repeater 的 VDD3/复位（repeater 挂在 eUSB2 与 D+/D- 之间，PHY 通了但 repeater 不工作照样不通）。
   - **EBS 行为**：DWC3 在 `UsbFnDriverBindingStart` 里 `CreateEventEx`（0x1a1c..0x1a3c）注册
     事件组 GUID **`27abf055-b1b8-4c26-8048-748f37baa2df`**（注意末段不是标准
     `gEfiEventExitBootServicesGuid` 的 `…ba1e3`，是 QCOM 自定的组），回调 = **0x1c14
     `UsbfnExitBootService`**：清 `dev+0x180` → **0x609c**（内部走 `0x61e0(dev,0)` 断连：
     `0xe9d4` 清 QSCRATCH 上电位 + `0x4b00` HandleDisconnect 等 controller halt，带 Stall 超时）
     → `0x37e8`（释放传输资源：free dev+0xdd0、排空 dev+0x9b8 链表）→ 释放缓冲区与事件。**UsbConfigDxe 里没有找到 EBS 回调**（它的
     "关 LDO" 在 DriverEntry 里投 0）。
   - 因此"ABL 的 EBS 撤掉了 ldob2 投票、我们没补回来"这个假设，**在 thor 原厂 DXE 里成立的方向是：
     原厂只在端口 ops（0x89c0 等）被调用时才投票/解复位/初始化 repeater**；如果我们的启动流程
     没有走到那条路径（或走到了但 NPA→PmicDxe→SPMI 打不通），repeater 就一直没有 VDD3/复位。
     这与"手动置 RUN_STOP=1 后 10 s GEVNTCOUNT=0、PC 端完全无设备"的最简解释一致。

4. **挂死候选排序**（详见 §4）：① UsbConfig 端口 ops 里 NPA/PMIC GPIO/I2C 这条"供电+复位"链
   （尤其 NPA→PmicDxe→SPMI 与 PMIC GPIO，它们跨模块且依赖 SPMI/ADSP 侧状态）；
   ② DWC3 连接路径 0x61e0 → 0x6274 ChargerPort（有界，最多 100×10 ms，不是死循环）；
   ③ 0x3868 核心初始化里的 halt/复位等待（都是 Stall + 计数，有界）；
   ④ 断言死循环（`b .` 自跳）——只有在中断被屏蔽时才会导致"采样停止"。

---

## 1. 交付 1：协议实例与 HandleEvent 的 RVA（证据）

```
UsbDeviceDxe .data:                     UsbDeviceDxe .text:
0xb0a8  GUID d9d9ce48-…-2a3b927dc6c1
0xb0f8  0x0000000010000001   Revision   0x1520 UsbDeviceStart
0xb100  0x1520  Start                 0x169c UsbDeviceSend
0xb108  0x169c  Send                   0x1728 UsbDeviceHandleEvent   ← 本文主角
0xb110  0x1728  HandleEvent            0x1a74 AllocTransferBuffer
0xb118  0x1a74  AllocateTransferBuffer 0x1af8 FreeTransferBuffer
0xb120  0x1af8  FreeTransferBuffer     0x1b50 Stop
0xb128  0x1b50  Stop                   0x1c2c AbortXfer
0xb130  0x1c2c  AbortXfer              0x1c88 SetEndpointStallState
0xb138  0x1c88  SetEndpointStallState  0x1ce8 UsbDeviceStartEx
0xb140  0x1ce8  StartEx
```

安装点（`gBS+0x148` = InstallMultipleProtocolInterfaces）：

```
2028:  stp   x29, x30, [sp, #-0x20]!
2038:  adrp  x1, 0xb000
2044:  add   x1, x1, #0xa8        ; &gQcomUsbDeviceGuid
2048:  add   x2, x2, #0xf8        ; &Interface (0xb0f8)
2058:  ldr   x8, [x8, #0x148]
205c:  blr   x8                  ; InstallMultipleProtocolInterfaces(&handle,&guid,&iface,NULL)
```

`HandleEvent` 本体（0x1728）第一件事就是把事件问 DWC3 驱动要：

```
1728:  sub   sp, sp, #0x70
1758:  str   wzr, [x0]            ; *Msg = 0
1760:  sub   x1, x29, #0x4        ; &Message (UINT32)
1764:  mov   x2, sp               ; &PayloadSize (预置 0x20)
1768:  add   x3, sp, #0x8          ; &Payload
176c:  ldr   x0, [x8, #0x450]      ; gUsbfnIo (由 0x1fac 的 LocateProtocol 缓存)
1770:  mov   w8, #0x20
1774:  str   x8, [sp]
1778:  ldr   x9, [x0, #0x48]       ; EFI_USBFN_IO_PROTOCOL.EventHandler
177c:  blr   x9                    ; === UsbfnDwc3Dxe 0x2e78 ===
1788:  ldur  w0, [x29, #-0x4]
178c:  cbz   w0, 0x1870            ; 无事件 → 直接返回 EFI_SUCCESS
1798:  bl    0x21fc                ; DevSmProcessEvent(dev, size, payload)
```

`UsbConfig` 协议（DWC3 侧 `dev+0xa8` 指向的接口）GUID = **`e722b03f-b250-42ce-8ebd-5bd51812d037`**
（UsbConfigDxe 0x170c8），实例模板 0x171e8 被 memcpy 到 **0x17448**（`0x3c38..0x3c58`，
长度 0xb8）。函数表（This 相对偏移）：

```
+0x08→0x2dd0  +0x10→0x2fe0  +0x18→0x3370  +0x20→0x37e8  +0x28→0x3800
+0x30→0x61f8(GetSSUsbFnConnStatus)     +0x38→0x3918  +0x40→0x5f90  +0x48→NULL
+0x50→0x4840  +0x58→0x53c8  +0x60→0x3588  +0x68→0x36b8  +0x70→0x5c00
+0x78→0x5fb8  +0x80→0x6048  +0x98→0x6428  +0xa0→0x6750  +0xa8→0x6980  +0xb0→0x6c38
```

---

## 2. 交付 2：首次 HandleEvent 的调用链（含 RVA）

### 2.1 DWC3 EventHandler = 0x2e78（UsbfnDwc3Dxe）

```
2e78:  sub sp,sp,#0x60 …
2ec4:  mov  w9,#0x7375 ; movk w9,#0x6662   ; "usbf" 签名
2ecc:  ldr  x10,[x8,#-0x8]!                ; This-8 = device 上下文
2f1c:  add  x23, x19, #0x1b8               ; &EventList
2f24:  bl   0xca40                         ; IsListEmpty
2f2c:  b.eq 0x2f5c                         ; 非空 → 出队路径
2f30:  mov  x23, xzr                       ; 空队列路径
2f38:  bl   0x63c0                         ; ★ 状态刷新（读连接状态/DCTL）
2f4c:  str  w8, [x21]                      ; *Message
2f50:  str  xzr, [x20]                     ; *PayloadSize = 0
2f54:  cbnz x23, 0x3048
2f58:  b    0x3060                         ; return EFI_SUCCESS
```

出队路径（2f5c..305c）只是链表操作（`0xc9f8 GetFirstNode` / `0xca90 RemoveEntryList` /
`0xc960 InsertTailList`），把事件 `type = [entry+0x10]` 翻译成
`EfiUsbMsgController/…`，并按类型给出 payload 长度 4/8/0x20（2f80..2fe8）。

### 2.2 空队列时的状态刷新 0x63c0

```
63d8:  ldrb w8,[dev,#0x180]        ; "已初始化/已供电"标志
63e0:  cbz  w8, 0x6450             ; 0 → 打印并返回
63e4:  ldr  x0,[dev,#0xa8]         ; UsbConfig 协议
63e8:  ldrb w8,[x0,#0x90]          ; 模板该字节 = 0（0x17278），全文件无写入点 → 恒 0
63ec:  cbz  w8, 0x6474
…
6474:  ldr  x8,[x0,#0x30]          ; UsbConfig->[0x30]
6478:  add  x2, x29, #0x1c         ; &connected
647c:  ldr  w1,[dev,#0xb0]         ; core/port 索引
6480:  blr  x8                     ; → UsbConfigDxe 0x14d0 → 0x61f8
6488:  ldrb w9,[dev,#0x181]        ; 之前是否已连接
6490:  cbz  w9, 0x64c4             ; 之前未连接
6498:  … 0x64c8: bl 0x61e0(dev, 1) ; ★ 连接动作（见 2.3）
6400:  ldr  x8,[dev,#0x1e0]        ; DWC3 基址 = 0x0A600000
6404:  mov  w9,#0xc704
6408:  add  x0,x8,x9 ; bl 0xbfcc   ; 读 DCTL
6410:  tbz  w0,#0x1f, 0x6468       ; RUN_STOP==0 → 直接返回
6414:  ldrb w8,[dev,#0x188]        ; ==5 ?
6430:  ldr  x8,[x0,#0xa8]          ; UsbConfig->[0xa8] = 0x6980
643c:  bl   0x4ed0                 ; UsbfnDwcEventHandler（抓硬件事件）
```

> 也就是说：`53 号 DCTL 的 RUN_STOP=0` 时，这条路径会"什么都不做就返回"；
> 你的实测 `DCTL=0x00F00000`（RUN_STOP=0）正说明 **0x6400 之后不会跑**，
> 挂死只能发生在 0x61f8 / 0x61e0 里面。

### 2.3 连接动作 0x61e0（DWC3）

```
61e0:  …
61f8:  and  w8,w1,#0xff ; cmp w8,#1
6200:  strb w1,[x0,#0x181]         ; 记录 connected
6208:  ldr  x8,[dev,#0xa8] ; ldrb w8,[x8,#0x90]
6210:  cbz  w8, 0x6274             ; 恒为 0 → ★ 走 ChargerPort 轮询
621c:  ldr  w0,[dev,#0x17c]        ; core 索引
6220:  ldr  x1,[dev,#0x1e8]
6224:  bl   0xe9d4                 ; 断连时：清 QSCRATCH 上电位（见 2.4）
6228:  bl   0x4b00                 ; HandleDisconnect（等 halt，Stall+超时）

6274:  x22 = 0                     ; 计数
6280:  w21 = 0x2710 (10000)
6284:  loop:
         bl 0xea0c                 ; LocateProtocol(PmicSmbchg 7ef17de0-…) + ChargerPort(core,&port)
         if err → 62e4 "PmicSmbchgProtocol->ChargerPort() failed with error: %r. Assume SDP"
         if port==8 → 62a0: gBS->Stall(10000us)
         if x22==0x64 → 62f4 "…timeout: %d. Assume SDP"
         x22++; if port<2 → 6314 ; ==2 → 5dc(1500) ; ==7 → 1f4(500) ; else 报错
6314:  bl 0xe99c                   ; ★ QSCRATCH 上电（w0=core）
6324:  bl 0x3868                   ; ★ UsbfnDwcCoreInitImpl
6338:  bl 0xbfcc / 0xc004          ; ★ 读 DCTL → orr #0x80000000 → 写回（RUN_STOP）
```

**0x6274 这个循环是有界的（100 次，每次 10 ms）**，它本身不会造成"永不返回"，
但如果 `ChargerPort()`（0xea0c → 别的模块的 PMIC SMB 协议 `+0x20`）内部挂住，
外层这个有界循环就保护不了（`Stall` 也压不住）。注意 thor 的 `QcomPkg/Drivers` 里
**没有任何模块安装这个 SMBCHG 协议**（只有 UsbConfigDxe / UsbfnDwc3Dxe / UsbPwrCtrlDxe
三个消费者），所以正常情况是 `LocateProtocol` 立刻失败 → 打印 "Assume SDP" → 走 SDP。

### 2.4 供电/PHY 的 MMIO 与 NPA/GPIO（UsbConfigDxe）

```
e99c:  cbz  w0, e9a4 ; ret            ; core!=0 直接返回
e9a4:  mov  w8,#0x8810 ; movk w8,#0xa6f,lsl#16   ; 0x0A6F8810 (QSCRATCH)
e9ac:  ldr w9,[x8] ; orr w9,#0x00100000 ; str
e9b8:  ldr w9,[x8] ; orr w9,#0x10000000 ; str
e9c4:  ldr w9,[x8,#0x20] ; orr w9,#0x01000000 ; str    ; 0x0A6F8830
e9d4:  反向清位（断连用）
dc70:  mov  w19,#0x3054 ; movk w19,#0x88e,lsl#16       ; 0x088E3054（eUSB2 PHY）
dc8c..: str w21,[x19,#0x40] / stur w21,[x19,#-4] / str w8,[x19] / … +0xdc,+0x44,+0x64,
        +0x8,+0xc,+0x4,+0x14,+0x18,+0x1c,+0x10          ; PHY 寄存器初始化序列
```

---

## 3. 追加问题：repeater / eUSB2 PHY 的"上电 + 解复位"到底由谁做

### 3.1 端口 ops 表（UsbConfigDxe 0x8698，AllocateZeroPool(0xc8)）

```
871c:  mov w0,#0xc8 ; bl 0xc1a4        ; AllocateZeroPool
8798:  [ops+0x08] = 0x89c0             ; ← 含 LDO 投票 + repeater 复位 + PHY 初始化
87ac:  +0x10=0x9020  +0x18=0x90f0  +0x20=0x91c0  +0x28=0x9378  +0x30=0x8600
87fc:  +0x38=0x9480  +0x40=0x9780  +0x48=0x9868  +0x50=0x9918  +0x58=0x99d8
884c:  +0x60=0x9aa0  +0x68=0x9b68  +0x70=0x9bb0  +0x78=0x9bd8
8894:  [ops+0x80] = 5                  ; DWC3 core 号
889c:  mov  w9,#0xa600000              ; ★ DWC3 基址写死在这里
88a0:  [ops+0x88] = 0x0A600000
```
（x0 != 0 的分支 `0x8924` 是第二个实例，对应 core 6。）

### 3.2 LDO（ldob2 / usb_hs1 / usb_ss1）

```
9c48  LDO 初始化/上电（被 0x8698 的 ops 构造在 0x894c 调一次，也被 0x7ce0 调）：
  9d60:  adrp x0,0x17000 ; add x0,x0,#0xea0   ; &gNpaClientSS1
  9d6c:  x1 = 0x14f5b "/pmic/client/usb_ss1"
  9d78:  bl 0xa728                            ; create sync client
  9d7c:  … 0x17ea8 & 0x14f78 "/pmic/client/usb_hs1" ; bl 0xa728
  9da4:  bl 0xe1c8                            ; EUD 是否激活
  9dbc:  打印 "EUD is active. PRIM USB2PHY LDO ON"（0x14f95）
  9de0:  mov w1,#2 ; bl 0x7fd0                ; ★ usb_hs1 = 2（on）
  9e44:  再取另一个协议 +0x8 → +0x8 …

89c0  端口上电主序列（ops+0x08）：
  8b00:  ldr x0,[0x17ea0] ; mov w1,#2 ; bl 0x7fd0   ; usb_ss1 = 2
  8b18:  ldr x0,[0x17ea8] ; w1=2      ; bl 0x7fd0   ; usb_hs1 = 2
  8ba0:  bl 0x7ce0  ; 8be8/8c30 bl 0x7e68 ; 8c68 bl 0x7ce0
  8d20:  bl 0x8158    ; 8d28: bl 0x8308             ; ★ repeater 复位（见 3.3）
  …
7b60  关闭（DriverEntry 0x3c18 调用）：
  7c34:  ldr x0,[0x17ea0] ; w1=0 ; bl 0x7fd0        ; usb_ss1 = 0
  7c4c:  ldr x0,[0x17ea8] ; w1=0 ; bl 0x7fd0        ; usb_hs1 = 0
7fd0 → 0xdb78: LocateProtocol(NPA) ; [npa+0x28](client, state)
0xa728 → 0xdacc: LocateProtocol(NPA) ; [npa+0x10](name, ., 0x40, 0, NULL, &client)
```

**NPA 协议 GUID = `79d6c870-725e-489e-a0a1-27e7a5d0cb35`**（UsbConfigDxe 0x17148；
同一 GUID 也在 NpaDxe.efi 里 → 由 NpaDxe 安装）。
NPA 的 `/pmic/client/usb_*` 节点由 **PmicDxeLa.efi** 实现（字符串 `pm_ldo_driver.c`、
`unable to set ldo pmic=%d, periph=%d, value=%d`、`NPA Log`、`ldo-settling-uS`），
也就是说 **LDO 真正的开关最终落到 PMIC（SPMI）写**。

### 3.3 repeater 复位（PMIC GPIO）

```
e358  usb_shared_repeater_reset(int arg):
  0e384: 打印 "usb_shared_repeater_reset: %d"（你日志里那两行就是这里，arg=0）
  0e390:  ldr x8,[0x17f68]                 ; gPmicGpioProtocol
  0e394:  cbz x8 → 0xe3ec: LocateProtocol(&guid 0x17178, NULL, &0x17f68)
  0e398:  ldr x8,[x8,#0x8]                 ; PMIC GPIO 协议 +0x08
  0e39c:  w0=2, w1=6, w2=0 ; blr           ; PMIC2 GPIO6 = 0
  0e3b0:  gBS->Stall(0xc8 = 200us)
  0e3bc:  [proto+8](2, 6, 1)               ; 拉高
  0e3d8:  return 1
  失败路径打印 "Failed to open PMIC GPIO protocol Status"（0x16486）
```
PMIC GPIO 协议 GUID = **`4bc5c54b-a44c-8835-d1bc-d29cc2025d4a`**（0x17178，由 PmicDxeLa 安装）。
`(2,6)` 与 DT 的 `reset-gpio = <&pm8350c_gpios 7 …>` 一致（DT 从 1 编号）。

### 3.4 repeater 寄存器初始化（I2C）

```
e4e8..:  bl 0xe44c                       ; 打开/探测（"usb_repeater_init…"）
e598:    loop 17 次：
           ldrb w1,[x23,#-1]             ; reg
           ldrb w2,[x23]                 ; data
           mov  w3,#8                    ; 8 bit
           bl   0xe968                   ; ↳ 0x10570 I2C 传输（超时 0x9C4）
           tst  w0,#0xff ; b.eq 失败返回
e5c4:    mode 0/1/2 → reg0x00 写 0xFB/0xF1/0xF5
e624:    回读校验（0x17fd0 表），不匹配打印 "read tune failed" / "read reg|data"
```

寄存器表（UsbConfigDxe RVA **0x16547**，17 组）：
`(00,00) (01,08) (18,03) (02,07) (19,01) (03,08) (1A,01) (04,07) (1B,03) (05,08)
(1C,01) (06,07) (1D,03) (07,08) (1E,03) (08,07) (1F,01)`

失败打印格式：`0xe9d0..0xe9e0` 先 `ldurb w1,[x29,-4]`（= data），再
`bfi w1, w19, #16, #8`（把 **reg 放进 bit16..23**）→ 输出的是 `(reg<<16)|data`。
所以日志 `usb_shared_i2c_write, write failed reg|data: 393280`
= **reg 0x39，data 0x80**（该值不在上表的初始化序列里 → 来自后续 tune/mode 写），
说明 **I2C 从机（0x4F）没有响应**（NAK/超时），这与"repeater 无 VDD3 或一直处于复位"吻合。

### 3.5 EBS（ExitBootServices）

```
UsbfnDwc3Dxe：
  1a1c:  adrp x2,0x1000 ; add x2,x2,#0xc14      ; NotifyFunction = 0x1c14
  1a20:  adrp x4,0x16000 ; add x4,x4,#0x38      ; EventGroup = 27abf055-…-37baa2df
  1a34:  ldr  x8,[x8,#0x170] ; blr              ; gBS->CreateEventEx(EVT_NOTIFY_SIGNAL,
                                                ;   TPL_CALLBACK, 0x1c14, dev, &group, &dev->0xc8)
1c14 UsbfnExitBootService(Event, dev):
  1c30:  bl 0x609c        ; 清 dev+0x180；若已连接 → 0x61e0(dev,0)
                          ;   → 0xe9d4 清 QSCRATCH 上电位 → 0x4b00 HandleDisconnect(等 halt)
  1c38:  bl 0x37e8        ; 释放传输资源：free(dev+0xdd0)、清空 dev+0x9b8 链表并 free 每项 +0x450
  1c48..: 释放 16 个 endpoint 缓冲、dev+0x608、dev+0xdf8/0xe00，关闭 Event(dev+0xc8)
UsbConfigDxe：未发现 EBS 回调（其唯一"关电"是 DriverEntry 的 0x7b60 投 0）
```

> 结论：**thor 原厂 UEFI 里，repeater 的 VDD3 和复位只在端口 ops 被调用时才建立**，
> EBS 侧只做 DWC3 的停控制器与 QSCRATCH 掉电，不动 PMIC LDO。
> 我们这套启动如果没把 UsbConfig 的端口 ops 跑到，就等于"从来没给 repeater 上过电"。

---

## 4. 交付 3：挂死候选（按在你们环境下的可能性排序）

| # | 位置 | 等待什么 | 有界? | 判断 |
|---|------|----------|--------|------|
| **1** | **NPA→PmicDxe→SPMI**（UsbConfig 0x7fd0/0xdb78 → PmicDxe 的 `pm_ldo_driver`） | NPA 请求完成；PmicDxe 内部对 PMIC 的 SPMI 事务 | **看不到界**（跨模块） | **最可能**。你们的 SPMI bus1（APID ≥ 0x200）写会同步外部异常，而 PmicDxe 的 LDO 写正是"pmic=%d, periph(APID)=%d" 的 SPMI 写；这条链一旦在半路（GLink/IPCC 或 SPMI 完成等待）挂住，就会表现为"进 HandleEvent 后不再返回"，并且 LDO 永远不上电 → repeater 无电 → 后面手动置 RUN_STOP 也完全无设备。 |
| **2** | UsbConfig `0x61f8` → `0x2cd8` / `0xb210` → 端口上下文 | 读缓存态（`[ctx+0x10]`） | 是 | 纯内存读取，基本排除；除非 ctx 未初始化导致断言。 |
| **3** | DWC3 `0x6274` ChargerPort 轮询 | `PmicSmbchg->ChargerPort()` + `Stall(10ms)` ×≤100 | **是（≤1 s）**；但**内层调用无界** | thor 的 QcomPkg 里没有模块安装 SMBCHG 协议（`7ef17de0-…`），正常会立刻失败并 "Assume SDP"。若你们环境里恰好有别的模块装了它（走 ADSP/GLink），内层可能无界。 |
| **4** | DWC3 `0x3868` UsbfnDwcCoreInitImpl / `0x89e4` DwcInitialize | DSTS.DEVCTRLHLT、GUSB 复位完成、GEVNT 缓冲 | 是（`gBS->Stall` + 计数，0x4bf8..0x4d7c / 0xa280 / 0xaa58 都是这种形状） | 有界，但**可能非常慢**（每轮 1 ms~10 ms，轮数可到数百）；如果 DCTL/DSTS 因为核心被 ABL 掉电而不响应，就会耗尽这些超时后再报错。 |
| **5** | UsbConfig `0xe968→0x10570` I2C（QUP0 SE5 0x00994000） | QUP 状态位 + 2500（0x9C4）超时 | 是 | 你们日志已经证明它**会失败返回**（`393280`），所以不是"永不返回"，但它说明 repeater 侧电气不通。 |
| **6** | PMIC GPIO 协议 `+0x08`（0xe39c/0xe3bc） | PmicDxe GPIO 写（SPMI/PMIC GPIO 外设） | 看不到界 | 次高。它和 #1 同源（都要经 PMIC 通道）。 |
| **7** | 断言死循环 `b .`：`0x2fd8`（"…ASSERT: (NULL != Msg …)"）、`0x30b8`、`0xca8c`/`0xc95c` 等 BaseList 断言 | 无 | 死循环 | 只有在 **中断被屏蔽** 时才会表现为"PC 采样停止"。thor 这些断言都在普通 TPL 下（没找到 `msr daifset`），所以更可能看到串口输出而不是静默挂死。 |
| **8** | MMIO 到未上电/被墙的块 | — | — | DWC3 侧只用 `0x0A600000` 基址（DCTL 0xA60C704、QSCRATCH 0xA6F8810/0xA6F8830），这些你们**已经读过**；`0x088E3050..` 系列在 `0xdc70` 里也被读过（`usb_phy_init_success lane: 1`）。剩下的可疑 MMIO 都在 PmicDxe/UcDxe 等模块（SPMI、GCC、AOSS），不在本任务的四个二进制里。 |

**排序结论**：在"ABL 已经 ExitBootServices、Linux 起过、我们在 Gunyah 下"这个前提下，
最可能的第一现场不是 DWC3 自己的寄存器轮询，而是 **UsbConfig 的电源链（NPA → PmicDxe → SPMI，
以及 PMIC GPIO）**：它同时解释 (a) 首次 HandleEvent 不返回、(b) DCTL.RUN_STOP 一直是 0
（因为 `0x61e0` 在写 RUN_STOP 之前就卡在 0x6274/0x6314 之前的某一步）、
(c) 手动置 RUN_STOP 后依然完全没有设备（repeater 从来没上电/解复位）。

---

## 5. 交付 4：loader 能直接做的最小实验 / 最小改动

> 目标：**先把"repeater 有没有电/复位"这件事变成可观测**，再决定要不要绕过 UsbConfig。

### 实验 A（最便宜、判别力最强）：手动走一遍 UsbConfig 的端口上电链

如果 loader 里能 `LocateProtocol({e722b03f-b250-42ce-8ebd-5bd51812d037})` 拿到 UsbConfig 协议，
就在 `StartEx` 成功之后、第一次 `HandleEvent` 之前，**先自己调一次端口上电**：
按 §1 的偏移表，最相关的是 `+0x98`(0x6428) / `+0xa0`(0x6750) / `+0xb0`(0x6c38)
（这些是 UsbConfig 的 Port/Connect 类入口，内部会走 ops+0x08 = 0x89c0）。
调完再读 `DCTL`，并观察串口是否出现
`usb_shared_repeater_reset: 0`、`ssusb_phy_init_success lane: …`、
以及是否还出现 `usb_shared_i2c_write, write failed reg|data: …`。
- **若 I2C 失败消失** → 说明之前只是"没跑这条链"，问题解决方向是流程顺序，不是电气。
- **若 I2C 仍然失败（例如还是 0x39|0x80）** → repeater 确实没电/在复位，进实验 B/C。

### 实验 B：绕过 NPA，直接确认 PMIC LDO2（ldob2 / pm8350_l2）

两条路，按可行性选：

**B1（推荐，纯 UEFI 协议，不需要碰 SPMI 寄存器）——用 NPA 协议自己投票**
```
GUID  : 79d6c870-725e-489e-a0a1-27e7a5d0cb35      (NpaDxe 安装)
+0x10 : CreateClient(name, ?, flags=0x40, 0, NULL, &Client)   ; 见 0xa728/0xdacc
+0x28 : IssueRequest(Client, state)                            ; 见 0x7fd0/0xdb78
+0x90 : IssueRequest(Client, state, payload)                    ; 见 0x8b54
调用序列（完全复刻 UsbConfigDxe 0x9d60..0x9de4 / 0x8b18）：
  CreateClient("/pmic/client/usb_hs1", NULL, 0x40, 0, NULL, &c1);
  CreateClient("/pmic/client/usb_ss1", NULL, 0x40, 0, NULL, &c2);
  IssueRequest(c1, 2);  IssueRequest(c2, 2);        // 2 = on（UsbConfig 用的就是 2）
  gBS->Stall(2000);                                  // 让 LDO 稳定（DT: ldo-settling-us）
```
然后回调实验 A 的 repeater 初始化 / 直接读 repeater reg0x00，看 I2C 是否还 NAK。
如果 `CreateClient` 直接失败（NPA 里没有这个 dash 节点）→ 说明我们这套 UEFI 里
`/pmic/client/*` 根本不存在，那就必须走 B2。

**B2（直接 SPMI）——先确认"能不能看到 LDO2"，再谈写**
- SM8450 有 **两个** SPMI arbiter 实例（`thor-stock.dts` 10021 / 11132）：
  - bus0: `cnfg=0x0C42D000, core=0x0C400000(+0x3000), chnls=0x0C500000(0x400000),
    obsrvr=0x0C440000(0x80000), intr=0x0C4C0000`
  - bus1: `cnfg=0x0C432000, core=0x0C400000, chnls=0x0C500000, obsrvr=0x0C440000,
    intr=0x0C4D0000`（`qcom,bus-id = <1>`，`depends-on-supply` = bus0）
- **APID 查找方法（来自 thor 的 SPMIDxe，v7 arb）**：
  - APID→(owner/PPID) 映射表：`core + 0x2000 + 4*apid`
    （SPMIDxe `0x2eb0: add x22,x22,#0x2,lsl#12` → `0x2eb4: ldr w9,[x22,x21,lsl#2]`；
    随后 `tst w9,#0xfff00` 判断这一项是否有效）。
  - 每个 APID 的通道寄存器：`core + 0x100100 + (apid<<12)`
    （SPMIDxe `0x2fec: add x8,x8,x9,lsl#12` + `0x2ff0: mov w9,#0x100 / movk w9,#0x10,lsl#16`
    → `ldr w10,[x8,x9]`，再 `bfxil w10,w3,#0,#1` 写 bit0）。也就是
    **`0x0C500100 + apid*0x1000`**（与 DT 的 `chnls=0xC500000` 对得上；0x400000 空间
    = 0x400 个 APID × 0x1000）。
  - PPID 表（每项 6 字节）：`[ctx+0x20] + ppid*6`（SPMIDxe `0x2fa8: madd x10,x9,#6,x10`；
    `byte1 & 0x1f` = owner EE，`byte1 & 0x20` = 可写标志）。
  - **观察者通道**：`obsrvr = 0x0C440000`（0x80000）。它是"只读旁路"，配置方式在本轮
    没有把 SPMIDxe 的 observer 分支完整走完（见 §7 未完成项），**不建议把它当作第一手段**。
- 判别实验（**只读**，风险最低）：先用上面公式
  `0x0C400000 + 0x2000 + 4*apid` 逐个 apid（0x00..0x3FF）读映射项，
  筛出"非 0 且 owner 位 == 我们的 EE"的 APID；再看这些 APID 的
  `0x0C500100 + apid*0x1000` 是否可写（你们已知 APID ≥ 0x200 会 abort →
  **如果 LDO2 就在 ≥0x200 里，那"写 EN"这条路在 Gunyah 下就是走不通的**，
  必须回到 B1 或让 ABL 侧保留 LDO）。
- PMIC5 LDO 的寄存器偏移（EN_CTL/STATUS1 等）**我没有从给定二进制里核实**，
  所以不在这里给死数字（见 §7）。

### 实验 C：repeater 复位 GPIO 的可观测化

```
PMIC GPIO 协议 GUID : 4bc5c54b-a44c-8835-d1bc-d29cc2025d4a   (PmicDxeLa 安装)
函数表 +0x08        : fn(PmicIndex, GpioNum, Level)           ; 见 0xe39c/0xe3d0
调用序列（复刻 0xe358）：
  fn(2, 6, 0); gBS->Stall(200); fn(2, 6, 1);
```
建议在 StartEx 之后**手动做一次**，然后再让 UsbConfig 跑 repeater 初始化。
如果"手动复位 + 手动 LDO"之后 I2C 仍然 NAK，就基本可以判定 repeater 器件/供电轨
（`pm8350_s10` 1.8 V 与 `pm8350_l2` 3.072 V）中至少有一路没起来。

### 关于"补丁"
没有可靠依据去改这几个 EFI 的字节（hang 点跨模块，且补丁会让后面状态不一致）。
如果一定要在 UEFI 里加保护，最小、可回退的形态是**给 `0x6274` 的 ChargerPort 轮询加计数
上限**（现在已经是 100 次，改小到 1 只会省 1 秒，判别力低），或在 `0x61e0` 入口前
把 `dev+0x188/0x181` 状态打印出来——都不解决电气问题，因此本节不提供 old/new 字节补丁。

---

## 6. 与"loader 侧"直接相关的地址/协议速查

| 用途 | GUID / RVA | 备注 |
|------|-----------|------|
| QCOM_USB_DEVICE 协议 | `d9d9ce48-44b8-4f49-8e3e-2a3b927dc6c1` | UsbDeviceDxe 实例 0xb0f8，HandleEvent=0x1728 |
| QCOM USB CONFIG 协议 | `e722b03f-b250-42ce-8ebd-5bd51812d037` | UsbConfigDxe 实例 0x17448；+0x30 取连接状态、+0x98/+0xa0/+0xb0 端口类入口 |
| EFI_USBFN_IO(扩展) | `32d2963a-fe5d-4f30-b633-6e5dc55803cc` | UsbfnDwc3Dxe：EventHandler=+0x48→0x2e78，Transfer=+0x50，`+0x68`/`+0x88`/`+0x90` 为 QCOM 扩展（StartEx 里调 `+0x78`/`+0x70`/`+0x90`） |
| NPA 协议 | `79d6c870-725e-489e-a0a1-27e7a5d0cb35` | NpaDxe；+0x10 CreateClient，+0x28 IssueRequest(client,state)，+0x90 带 payload |
| PMIC GPIO 协议 | `4bc5c54b-a44c-8835-d1bc-d29cc2025d4a` | PmicDxeLa；+0x08 = Set(PmicIdx, Gpio, Level) |
| PMIC SMBCHG 协议（消费者） | `e07df17e-e79e-4150-9378-50623a14994a` | 只在 UsbConfig/UsbfnDwc3/UsbPwrCtrl 中出现，thor 的 QcomPkg/Drivers 里**没有提供者** |
| DWC3 基址 | `0x0A600000` | UsbConfigDxe 0x889c 写死（ops+0x88）；DWC3 由 `UsbConfig+0x08`(0x2dd0) 取到并存 `dev+0x1e0`；DCTL=+0xC704，QSCRATCH=+0xF8800/+0xF8810/+0xF8830 |
| eUSB2 PHY 基址 | `0x088E3000` | UsbConfigDxe 0xdc70 直接写（+0x50/+0x54/…/+0x94） |
| repeater I2C | 从机 `0x4F` | UsbConfigDxe，17 组初始化表 @0x16547，写入口 0xe968→0x10570（超时 0x9C4） |

---

## 7. 做不到 / 未验证的部分（如实说明）

1. **没有把 PmicDxeLa 的 LDO/NPA 代码逐条反汇编完**：只确认了
   `pm_ldo_driver.c`、`unable to set ldo pmic=%d, periph=%d, value=%d`、
   `Locate NpaProtocol failed`、`ldo-settling-uS` 这些字符串和 NPA 插件存在。
   `/pmic/client/usb_hs1` 具体映射到哪个 PMIC/哪颗 LDO（是不是 `ldob2`）**没有静态证据**，
   所以 §5-B1 的"投票后 LDO2 就会起来"是推论，不是已验证事实。
2. **PMIC5 LDO 的 EN_CTL/STATUS1 偏移没有核实**：`thor-stock.dts` 里 LDO 是 `rpmh-vrm-regulator`
   （RPMh 资源，不暴露 SPMI 外设地址），所以无法从 DT 拿到 LDO2 的 SPMI 外设基址；
   我也没有在给定二进制里把 `pm_ldo_driver` 的表项解析出来。因此 §5-B2 只给了
   **APID 定位方法**，没给 LDO 寄存器偏移。
3. **SPMI observer（obsrvr 0x0C440000）的收发流程没有走完**：SPMIDxe 里存在多 EE/多 master
   的映射搬运代码（0x2efc..0x2f94），但我没有把它还原成"可以直接在 loader 里照抄的
   observer 读写序列"。所以 §5 把 observer 排在 B1 之后。
4. **UsbConfig 的端口 ops（ops+0x08 = 0x89c0）在本二进制里找不到直接调用点**
   （没有 `ldr xN,[..,#0x8]; blr` 形式的 ops+0x08 分发，也没有 `bl 0x89c0`），
   只能确认它被挂在 ops 表上。也就是说"谁在什么时机触发上电"这一环，
   我只能说"由 UsbConfig 的端口类入口经 ops 表调用"，**具体调用点未定位**。
5. **没有给出 EFI 补丁字节**：hang 点跨模块且没有静态确定的单点，硬补丁会引入
   更难排查的状态不一致；§5 全部是"外部可观测实验 + 只读探测"。
6. 触发第一次 HandleEvent 时的 **DWC3 队列是否真的为空** 无法静态判定；
   本文的主链是"空队列"分支。若你们的 DWC3 在 StartEx 里已经排进了事件，
   则会走 §2.1 的出队分支 → `DevSmProcessEvent(0x21fc)`，那条路我这一轮没有展开
   （DevSm 的状态机 + 它对 UsbDevDesc/Transfer 的调用在本任务里不是首要怀疑对象）。
7. **ABL / Linux 侧“怎么把 ldob2 关掉”不在本任务给的二进制里**，无法静态确认；
   本报告只能证明 thor 原厂 UEFI 侧（UsbConfig/UsbfnDwc3/UsbDevice）的行为，
   包括它们**不会**在 EBS 里主动关 repeater 供电与复位。

---

### 附：本轮新增/使用的脚本（都在 `E:/IOS/thor-uefi-full/analysis/`）

- `find_data.py`：在反汇编 dump 里按 `adrp/add` 追踪对某个数据 RVA 的引用（用来找 GUID、字符串、表项）。
- `fnmap.py`：函数边界 + 调用图（`fn` / `callers` / `calls` 三个模式）。
- `callers.py`：按 `bl`/`b`/`blr` 找某地址的调用者（早期版本）。
- `scan_imm.py` / `scan_mmio.py`：扫立即数构造的 MMIO 地址（结论：这三个 USB 驱动里
  没有直接写死的 MMIO 基址，DWC3 基址来自 UsbConfig 的 ops 表，见 §3.1）。
- 反汇编与索引：`thor-UsbDeviceDxe.disasm.txt`、`thor-UsbfnDwc3Dxe.disasm.txt`、
  `thor-UsbConfigDxe.patched.efi.disasm.txt`、`thor-UsbPwrCtrlDxe.disasm.txt` 及对应
  `*.handleevent-index.json`。
