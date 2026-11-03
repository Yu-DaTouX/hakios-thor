# thor UFSDxe / UsbConfigDxe：pong 精确补丁移植及 UFS 复位风险

## 结论

| thor 实际输入 | 文件偏移 (= 本文件 RVA) | 旧字节 | 新字节 |
|---|---:|---|---|
| Binaries/thor/QcomPkg/Drivers/UFSDxe/UFSDxe.patched.efi | 0x9A80 | 18 05 00 94 80 FD FF 35 | 21 00 80 52 64 05 00 94 |
| Binaries/thor/QcomPkg/Drivers/UsbConfigDxe/UsbConfigDxe.patched.efi | 0x5348 | C8 01 00 34 | 0E 00 00 14 |

`patch_thor_vendor.py` 已增加 `ufs`、`usb`；原有 tz、clock 保持不变，完整 SHA-256、旧字节、长度、输出哈希、新文件/分析目录限制均保留。

**关键输入更正：** 工作区里 pong 同时有 `.efi` 和 `.patched.efi`；实际 INF 明确绑定 `.patched.efi`。两份不是同一个内容。此次可以直接取得 pong 补丁前后差异，不必仅根据 README 猜测。thor 两个目录实际只有 `.patched.efi`，其相关位置仍是未补丁代码。

停止 PMIC 分析；本报告未重新分析或修改 PMIC/SPMI。

## 1. UFSDxe：精确改动是主动 START STOP UNIT / Active

### pong 补丁前后

整个 pong `UFSDxe.efi` 到 `UFSDxe.patched.efi` **仅 0x9B30..0x9B37 这连续 8 个字节不同**：

```text
0x9B30  1E 05 00 94 80 FD FF 35
     -> 21 00 80 52 6A 05 00 94
```

```asm
; pong 原 .efi
9B24: AA1303E0  mov x0,x19
9B28: 7103429F  cmp w20,#0xD0
9B2C: 54000381  b.ne 9B9C
9B30: 9400051E  bl AFA8
9B34: 35FFFD80  cbnz w0,9AE4
9B38: AA1303E0  mov x0,x19
9B3C: 94000879  bl BD20

; pong 实际 INF 使用的 .patched.efi
9B24: AA1303E0  mov x0,x19
9B28: 7103429F  cmp w20,#0xD0
9B2C: 54000381  b.ne 9B9C
9B30: 52800021  mov w1,#1
9B34: 9400056A  bl B0DC
9B38: AA1303E0  mov x0,x19
9B3C: 94000879  bl BD20
```

### thor 对应位置

与同样处理 `W20==0xD0` 的 open 流程对应，而不是将 pong 偏移直接照抄：

```asm
; thor 原始输入
9A74: AA1303E0  mov x0,x19
9A78: 7103429F  cmp w20,#0xD0
9A7C: 54000381  b.ne 9AEC
9A80: 94000518  bl AEE0
9A84: 35FFFD80  cbnz w0,9A34
9A88: AA1303E0  mov x0,x19
9A8C: 94000879  bl BC70

; thor 拟议补丁，未写入任何 EFI
9A80: 52800021  mov w1,#1
9A84: 94000564  bl B014
```

BL 的编码必须重定位为 thor 的目标：`0x9A84 + 0x564*4 = 0xB014`。**不能直接复制 pong 的 `6A 05 00 94`。**

### 为什么是 Wake/Active，而不是 NOP

两侧新目标构造相同 CDB：

```asm
; pong B0DC 内
B114: 52800368  mov w8,#0x1B
B124: 531C6E69  lsl w9,w19,#4       ; w19 保存参数 w1
B12C: 381E83A8  sturb w8,[x29,#-0x18] ; CDB[0] = START STOP UNIT
B130: 381EC3A9  sturb w9,[x29,#-0x14] ; CDB[4] = 0x10，当参数=1

; thor B014 内
B04C: 52800368  mov w8,#0x1B
B05C: 531C6E69  lsl w9,w19,#4
B064: 381E83A8  sturb w8,[x29,#-0x18]
B068: 381EC3A9  sturb w9,[x29,#-0x14]
B090: 94000925  bl D524             ; 发送命令
```

SCSI opcode 0x1B 是 START STOP UNIT；CDB[4]=0x10 表示 Power Condition Active。旧目标 AFA8 / AEE0 则将 CDB 清零、opcode 保持 0，符合 TEST UNIT READY，并含 sense 重试处理。因此 README 的“Sleep 改 Wake”是概述；**字节级实际行为是将此处 readiness 操作改为主动进入 Active**，不是简单跳过睡眠函数。

补丁还覆盖了旧的 CBNZ 错误检查：新 Active 调用返回后直接继续。后面 pong 9B60 / thor 9AB0 仍保留另一处 Active 调用。这是精确复现现有 pong 补丁，不擅自额外删改或恢复错误分支。

入口关联已确认：

```asm
; thor 主体内部，首次 open 使用 W1=0xD0
3560: 52801A01  mov w1,#0xD0
3564: 94001925  bl 99F8
...
; 99F8 内会进入上述 9A80 分支
```

所以这处补丁可以在加载阶段生效，而非仅在操作系统退出后才生效。但它不能修复到达 9A80 之前的寄存器访问/时钟问题。

## 2. UsbConfigDxe：EBS 中只跳过 USB0 的 IOMMU detach

### pong 精确差异

整个 pong 原/补丁文件只有一条指令不同（其中 3 个字节实际改变）：

```text
文件偏移 0x5348：C8 01 00 34 -> 0E 00 00 14
```

```asm
; pong 原 .efi
5340: D0000088  adrp x8,17000
5344: 3978E508  ldrb w8,[x8,#0xE39]
5348: 340001C8  cbz w8,5380
534C: 14000001  b 5350
5350: D0000088  adrp x8,17000
5354: F9471508  ldr x8,[x8,#0xE28]
5358: F9400D08  ldr x8,[x8,#0x18]
5360: F9471920  ldr x0,[x9,#0xE30]   ; domain
5368: 91351021  add x1,x1,#0xD44     ; "USB0"
536C: 2A1F03E2  mov w2,wzr
5374: B9400FE3  ldr w3,[sp,#0xC]    ; 0
5378: D63F0100  blr x8
5380: 14000001  b 5384

; pong .patched.efi，仅此指令替换
5348: 1400000E  b 5380
```

### thor 对应位置

```asm
; thor 原始输入
5340: D0000088  adrp x8,17000
5344: 3978E508  ldrb w8,[x8,#0xE39]
5348: 340001C8  cbz w8,5380
...
5354: F9471508  ldr x8,[x8,#0xE28]
5358: F9400D08  ldr x8,[x8,#0x18]
5360: F9471920  ldr x0,[x9,#0xE30]
5368: 91350C21  add x1,x1,#0xD43     ; thor 的 "USB0" 字符串移动了1字节
5378: D63F0100  blr x8
5380: 14000001  b 5384

; thor 拟议补丁
5348: 1400000E  b 5380
```

功能对应证据不只依赖 README：

- 初始化路径 4064..4098 从 HAL IOMMU 接口取得函数表并创建 domain，分别保存到 17E28 / 17E30。
- 41A4 取表 +0x10，使用 `domain,"USB0",0x03000000,0` 进行 attach，失败对应 `Failed to attach USB Arid ... HAL IOMMU domain`。
- EBS 中 5358 取同一表 +0x18，以 `domain,"USB0",0,0` 执行对应 detach。
- **538C 取 +0x08 的 domain destroy 仍会调用**，539C 后还将 domain 句柄置零。更早的 per-core cleanup 同样保留。

因此，README 的“USB Deinit Code Removed”不能理解成整个退出回调直接 RET。本次精确复现 pong 的 **跳过 IOMMU detach**，不扩大为取消全部 USB/PHY/时钟清理。

### ExitBootServices 注册链

```asm
; thor，事件组 GUID@17028
1924: 911CE042  add x2,x2,#0x738      ; callback RVA 1738
1928: 9100A084  add x4,x4,#0x28
1930: 52804000  mov w0,#0x200
1938: 52800101  mov w1,#8
1940: D63F0100  blr x8              ; CreateEventEx

1738: A9BE7BFD  stp x29,x30,[sp,#-0x20]!
1744: 94000E87  bl 5160             ; cleanup helper，包含5348
```

两者 GUID@17028 都是 `27ABF055-B1B8-4C26-8048-748F37BAA2DF`，即 ExitBootServices 事件组。

此补丁不应被解释为修复当前 #38 UFSDxe 加载时复位：UsbConfigDxe/EBS 尚未走到时，它没有作用。

## 3. UFS 入口的其他风险：事实与未证实部分

### 初始化大致顺序与可用分段点（thor RVA）

```text
1000 -> 1150 -> 构造函数列表1238 -> 14D8 -> 33A0
3404  创建 UFS_DRVR 原厂递归锁
3434  Locate HWIO
3458  映射 +UFS_MEM_UFS ->345C
34E4  映射 +UFS_MEM_ICE ->34E8
350C  HAL IOMMU setup A3F4 ->16BAC
3564  ufs_open(0,0xD0)，核心99F8
  997C -> A708
    A7D8 -> FB9C：硬件初始化
      FBC8 -> FAAC：取控制器base、申请电源/内存
      FC38 ->15E50：Clock protocol配置
      FC48：读控制器base+0x40E4
      FC88/FC90/FD00等：写控制器/PHY偏移
  9A80  本次补丁点（原TUR，改Active）
3568  首次open返回
35AC  读取设备信息
后续发布LUN/BlockIO、配置RPMB/GPT listener和事件
```

这里的 HWIO 映射及 IOMMU 配置成功都不意味着 EL2/hyp 允许每个寄存器页。UFS 的寄存器权限需另行用真实 ESR/FAR/ELR 或异常日志确认。

### A. 控制器 / PHY / GCC 直接访问确实存在

FAAC：1628C 返回实际 base，FADC 存到 host context+8。其后访问 MMIO，不是所有操作都通过 Clock/SCM：

```asm
FC44: F9400668  ldr x8,[x19,#8]      ; controller/PHY aperture base
FC48: B87B6908  ldr w8,[x8,x27]      ; x27=0x40E4
...
FC88: B835691F  str wzr,[x8,x21]     ; x21=0x4034
FC90: B83C6909  str w9,[x8,x28]      ; x28=0x40DC
```

BSP 161A0 中还硬编码 GCC 地址：

```asm
161AC: 528E0308 mov w8,#0x7018
161B0: 72A00308 movk w8,#0x18,lsl#16 ; 地址0x00187018
161B4: B940BD09 ldr w9,[x8,#0xBC]
161BC: B900BD09 str w9,[x8,#0xBC]
161C0: B9400109 ldr w9,[x8]
161C8: B9000109 str w9,[x8]
```

如果相关域被关闭或页面被 hyp 收回，可能出现外部中止、总线等待，或后续平台级 watchdog；**当前没有设备 FAR 证明是哪一页**，不能凭10秒复位直接认定 UFS PHY 或 GDSC。

### B. ICE 硬编码访问与安全 SCM 路径

11854 是另一个需注意的 ICE 初始化函数，由公开方法 186C 内的 1890 调用；不是证明每次入口都执行。控制字节 1EA30 初值为 0，此分支会直接访问：

```asm
119F4: 52900109 mov w9,#0x8008
119F8: 72A03B09 movk w9,#0x1D8,lsl#16 ; 0x01D88008
119FC: B940012C ldr w12,[x9]
11A00: B940012A ldr w10,[x9]
...
11A38: B94FF92A ldr w10,[x9,#0xFF8]  ; 0x01D89000
11A4C: B90FF92B str w11,[x9,#0xFF8]
11A50: B940692B ldr w11,[x9,#0x68]    ; 0x01D88070
```

另一分支通过 SCM/SHMBridge，SCM ID `0x02001005`，在11990作协议调用。BIST 本地轮询有100次边界，不是证明复位源；被撤销的页仍可能在第一次 LDR 即中止。诊断字符串：

- `Unknown ICE device at %lu, rev %d.%d.%d`
- `Wait bist status failed, reg 0x%x`
- `Failed to initialize ICE 0x%08x`
- `ScmSipSysCall() failed, Status = (0x%x)`

### C. 时钟与电源确实会重新请求

- 15E50 通过 Clock protocol 查询、启用/禁用、配置10个 UFS/PHY相关clock。包括 `gcc_ufs_phy_axi_clk`、`gcc_ufs_phy_ice_core_clk`、`gcc_ufs_phy_unipro_core_clk`、`gcc_ufs_phy_ahb_clk`、PHY aux/symbol clocks。
- 16A1C 通过 NPA 创建并投票 `/pmic/client/ufs0_vcc`、`vccq`、`vdda`、`vdda_core`。
- 当前文件没有提供一个已证实的“ABL已关闭某GDSC但此处没打开”的根因；外部 Clock/NPA 实现、实际电源状态与 hyp 权限未闭合。
- 原厂锁和同步协议也仍存在；但不是每次等待都能归结为调度器。

### D. 未找到入口主动复位的直接证据

已追踪的入口路径没有识别到显式 PSCI SYSTEM_RESET 或 gRT->ResetSystem 调用；RuntimeServices 缓存1DE00未见常规读引用。二进制有通用 SMC thunk，不能将其存在等同于复位请求。

因此约10秒自动复位仍可能是外部/安全侧 watchdog、总线/电源故障或其他模块回调；本次静态分析**不能给出复位原因码**，也不证明新UFS补丁一定解决复位。

### 最小下一步建议

1. 先只移植已确认的 UFS 八字节补丁；保留现有复位探针，不同时增加新的寄存器跳过。
2. 若仍复位，记录 3564/3568、A7D8/A7DC、FC38/FC3C、9A80/9A88 的前后标记；9A88是整个八字节补丁后的返回点。
3. 优先保留真实外部中止的 ELR/FAR/ESR 和进入次数，区分CPU寄存器中止、等待和无异常的平台复位。不要把屏幕不刷新等同CPU停止。
4. **不要把 SPMI 的假 DONE/丢写策略直接扩展到 UFS/ICE/PHY。** UFS包含DMA、命令队列、缓存和加密密钥；假完成可能造成错误DMA或存储损坏。仅 RAM 启动也不能保证没有实际存储写入。

## 4. SHA-256

| 文件 | SHA-256 |
|---|---|
| pong UFSDxe.efi（基线） | 5f4594ffa9ee748fcf1a680a6a317a083c26320207c813ea5dbf33bd989af444 |
| pong UFSDxe.patched.efi（实际使用） | 95f3f003737e57a86539a1800e2dbb104e581527ae4631a71ee65c3673e8bb0b |
| thor UFSDxe.patched.efi 输入 | c76d6f7522dcf69c6c7e8e6c5a978abbaf8bafca7dfddec115e43b3929029df6 |
| thor UFS预期输出 | d9531c679e818a5d59a88de73443d663292010c433328bc7f5e96fec7bcde786 |
| pong UsbConfigDxe.efi（基线） | 47e8f86396ce1e1b7be907c7859a6bb0b57994df60de68076c7ad8c7af00f15c |
| pong UsbConfigDxe.patched.efi（实际使用） | 83d85a9c54cac94a5db3a297a2dad49fc5fa0fc1caafea520f28e07e500cda16 |
| thor UsbConfigDxe.patched.efi 输入 | 2c90173448c379e87da5b551701c3d9bb2ff51acdedd94db13479eb29233c3e6 |
| thor USB预期输出 | 6b4ea2b59346fae043814289dbb9cbf505130da54ea9ec9781415e57f9e6556c |

## 5. 脚本与使用

脚本：`E:/IOS/thor-uefi-full/analysis/patch_thor_vendor.py`

```powershell
$analysis = 'E:\IOS\thor-uefi-full\analysis'
$root = '\\wsl.localhost\Ubuntu-24.04\home\thorbuild\hk\Mu-Silicium\Binaries\thor\QcomPkg\Drivers'
python "$analysis\patch_thor_vendor.py" ufs "$root\UFSDxe\UFSDxe.patched.efi" "$analysis\UFSDxe.thor-fixed.efi" --dry-run
python "$analysis\patch_thor_vendor.py" usb "$root\UsbConfigDxe\UsbConfigDxe.patched.efi" "$analysis\UsbConfigDxe.thor-fixed.efi" --dry-run
```

由用户移除 `--dry-run` 才生成新文件；不覆盖项目里的原文件。已经补丁的输入会被SHA检查拒绝。

六份输入 PE CheckSum 均为0，字段文件偏移0xEB0；无需为这些等价补丁修改它，脚本保持原有零字段。PE checksum不是加密签名。

## 边界与产物

只在 analysis 生成反汇编、索引、辅助脚本、报告，定点扩展既有 patch_thor_vendor.py。未构建、未访问设备、未修改源码/原始厂商EFI，未生成补丁EFI。实际存储可用性、USB退出后的行为以及当前10秒复位原因仍待设备验证。
