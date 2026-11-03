# thor：从 pong 补丁语义定位 TzDxeLA / ClockDxe 等价补丁

## 结论与边界

| thor 输入（相对 Binaries/thor） | 文件偏移 = RVA | 旧字节 | 新字节 | 含义 |
|---|---:|---|---|---|
| QcomPkg/Drivers/TzDxe/TzDxeLA.patched.efi | 0xF55C | 00 | 01 | 将 TZ 全局一次性初始化标志预置 TRUE |
| QcomPkg/Drivers/ClockDxe/ClockDxe.patched.efi | 0xBFFC | 37 E7 FF 97 | 1F 20 03 D5 | BL 0x5CD8 → NOP，与 pong 完全相同 |

这里的 `.patched.efi` 是输入文件名，不表示 thor 已经拥有这些补丁。两处输入均已实际核对，thor 尚未具备上述变化。

没有 pong 未补丁原件，不能恢复其历史完整 diff；以下结论来自 pong README、实际补丁后代码/数据语义、thor 对应结构与字节差异，不把两平台所有差异都视为补丁。

用户的新设备证据修正了原先判断：早期屏幕冻结不是 CPU 停止的证据；PSCI 显示其他核 OFF。当前不应优先做调度器停核或频率绕过实验。上述补丁的运行效果、实际停机根因仍待设备验证，静态等价不等于已经证实可以到 BDS。

## PE 布局

四个文件均为 AArch64 PE32+，ImageBase=0；本次涉及节的 PointerToRawData 与 VirtualAddress 相等，因此**本次列出的文件偏移恰好等于 RVA**，不应将这一性质推广到其他 EFI 文件。

- TzDxeLA：文件 0x11000 字节；`.text` RVA/raw=0x1000，大小 0xE000；`.data` RVA/raw=0xF000，大小 0x1000。
- ClockDxe：文件 0x31000 字节；`.text` RVA/raw=0x1000，大小 0x1A000；`.data` RVA/raw=0x1B000，大小 0x14000。
- PE header=0xE58；CheckSum 文件偏移=0xEB0，四份文件均为 00 00 00 00。
- 四份文件的 Security Directory 均为 (0,0)，没有 PE 证书表。这里不涉及后续 FV/胶囊或外部安全启动签名的有效性。

## 1. TzDxeLA：0xF55C 的全局布尔值

### 实际数据

`.data+0x550`（文件/RVA 0xF550）：

```text
pong: 00 00 00 00 00 00 00 00 00 00 00 00 01 00 00 00
thor: 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
                                             ^^ 0xF55C
```

该 `.data` 节除这一个标志外，观察到的其他差异只在 0xF710..0xF73F 的构建版本/日期字符串内。不是从大量零字节中随意选择候选：下面有两组读写交叉引用，明确证明它是一次性初始化标志。

### pong：读取标志，FALSE 才进入初始化，成功后设 TRUE

以下为 llvm-objdump 输出，左列为 RVA；中列为指令字（非小端字节排列）。

```asm
2DC4: B0000076  adrp x22, 0xF000
2DDC: 395572C8  ldrb w8, [x22, #0x55C] ; *(BOOLEAN *)(base+0xF55C)
2DE0: B90007FF  str  wzr, [sp, #4]
2DE4: 34000288  cbz  w8, 0x2E34       ; FALSE 才初始化
...
2E34: AA1403E0  mov  x0, x20
2E38: 9400005E  bl   0x2FB0
2E3C: AA0003F7  mov  x23, x0
2E40: B50009E0  cbnz x0, 0x2F7C
2E44: 52800028  mov  w8, #1
2E48: 391572C8  strb w8, [x22, #0x55C]
2E4C: 17FFFFE7  b    0x2DE8
```

### thor：同一地址、同一门控与成功写回

```asm
2DC4: B0000076  adrp x22, 0xF000
2DDC: 395572C8  ldrb w8, [x22, #0x55C]
2DE0: B90007FF  str  wzr, [sp, #4]
2DE4: 34000288  cbz  w8, 0x2E34
...
2E34: AA1403E0  mov  x0, x20
2E38: 9400005E  bl   0x2FB0
2E3C: AA0003F7  mov  x23, x0
2E40: B50009E0  cbnz x0, 0x2F7C
2E44: 52800028  mov  w8, #1
2E48: 391572C8  strb w8, [x22, #0x55C]
2E4C: 17FFFFE7  b    0x2DE8
```

两者还都有第二组交叉引用：

```asm
31F8: 90000076  adrp x22, 0xF000
3208: 395572C8  ldrb w8, [x22, #0x55C]
320C: 340001E8  cbz  w8, 0x3248
...
3248: AA1403E0  mov  x0, x20
324C: 97FFFF59  bl   0x2FB0
3250: B5000120  cbnz x0, 0x3274
3254: 52800028  mov  w8, #1
3258: 391572C8  strb w8, [x22, #0x55C]
325C: 17FFFFED  b    0x3210
```

### 初始化函数的 TZ 应用语义

共同的初始化函数是 RVA 0x2FB0，包含安全应用加载流程与错误断言。其 Keymaster 失败字符串交叉引用如下，证明不是无关 UI/调试布尔值：

```asm
; pong
3088: 90000041  adrp x1, 0xB000
3090: 91205821  add  x1, x1, #0x816 ; "Keymaster failed to load! Status = 0x%x"
3094: 94000820  bl   0x5114
...
30A4: 91224842  add  x2, x2, #0x892
30B0: 97FFFBEA  bl   0x2058
30C0: 91210021  add  x1, x1, #0x840 ; "Unable to load Keymaster using label Status:%d"
30CC: 94000812  bl   0x5114

; thor
3088: 90000041  adrp x1, 0xB000
3090: 911C7821  add  x1, x1, #0x71E ; 同一 Keymaster 失败字符串
3094: 94000820  bl   0x5114
...
30A4: 911E6842  add  x2, x2, #0x79A
30B0: 97FFFBEA  bl   0x2058
30C0: 911D2021  add  x1, x1, #0x748 ; 同一按 label 加载失败字符串
30CC: 94000812  bl   0x5114
```

因此最小等价补丁是预置 0xF55C 为 01，而不是修改 CBZ、跳过整个 DXE 入口，或误改邻近 0xF558（初始化函数内部的另一标志）。这使上述两个调用路径都不再执行 0x2FB0，保留其余 TZ 协议逻辑；不代表所有安全应用在所有启动环境下都无需初始化。

## 2. ClockDxe：0xBFFC，DCD 依赖时钟调用改 NOP

### 精确函数对应

两者 RVA [0xBE0C,0xC058) **除 0xBFFC 的四字节外，全部逐字节一致**。这里不是仅靠相似字符串推测地址。

README 将补丁概述为 DCD dependency enablement / 不重初始化 MDSS；实际指令落点更具体：在初始化函数内查询 `ClockDCDDisableDependencies` 列表后，NOP 掉逐项执行的时钟 disable 调用。不要误写成把 `ClockDCDEnableDependencies` 的 enable 调用也一起 NOP。

### pong：DCD 属性语义与已补丁指令

```asm
; enable 列表仍会执行，不是本次补丁点
BF08: 90000040  adrp x0, 0x13000
BF10: 912A4C00  add  x0, x0, #0xA93 ; "ClockDCDEnableDependencies"
BF14: 940003AF  bl   0xCDD0
...
BF70: 97FFE748  bl   0x5C90        ; 仍保留
...
BFA8: 90000040  adrp x0, 0x13000
BFAC: 910003E1  mov  x1, sp
BFB0: 912B5C00  add  x0, x0, #0xAD7 ; "ClockDCDDisableDependencies"
BFB4: 94000387  bl   0xCDD0
...
BFE0: F9404A60  ldr  x0, [x19, #0x90]
BFE4: 910043E2  add  x2, sp, #0x10
BFE8: 97FFD7D3  bl   0x1F34       ; 根据名称取 clock ID
BFEC: 350000C0  cbnz w0, 0xC004
BFF0: F9404A60  ldr  x0, [x19, #0x90]
BFF4: 2A1F03E2  mov  w2, wzr
BFF8: F9400BE1  ldr  x1, [sp, #0x10]
BFFC: D503201F  nop                ; 已补丁
C000: 34000100  cbz  w0, 0xC020
...
C014: AA1403E3  mov  x3, x20        ; x20 -> 0x13AF3
C01C: 94000624  bl   0xD8AC         ; "Failed to Disable DCD dependency clock %s"
...
C030: B5FFFD81  cbnz x1, 0xBFE0     ; 下一个列表项
```

### thor：对应调用仍存在

```asm
BFA8: 90000040  adrp x0, 0x13000
BFAC: 910003E1  mov  x1, sp
BFB0: 912B5C00  add  x0, x0, #0xAD7 ; "ClockDCDDisableDependencies"
BFB4: 94000387  bl   0xCDD0
...
BFE0: F9404A60  ldr  x0, [x19, #0x90]
BFE4: 910043E2  add  x2, sp, #0x10
BFE8: 97FFD7D3  bl   0x1F34
BFEC: 350000C0  cbnz w0, 0xC004
BFF0: F9404A60  ldr  x0, [x19, #0x90]
BFF4: 2A1F03E2  mov  w2, wzr
BFF8: F9400BE1  ldr  x1, [sp, #0x10]
BFFC: 97FFE737  bl   0x5CD8         ; 要移植的唯一指令变化
C000: 34000100  cbz  w0, 0xC020
```

被调函数在两者完全相同，按 clock ID 类型分派：

```asm
5CD8: B0000148  adrp x8, 0x2E000
5CDC: F941E908  ldr  x8, [x8, #0x3D0]
5CE0: 3941B508  ldrb w8, [x8, #0x6D]
5CE4: 37180128  tbnz w8, #3, 0x5D08
5CE8: D3507C28  ubfx x8, x1, #16, #16
5CEC: 71000D1F  cmp  w8, #3
5CF0: 54000100  b.eq 0x5D10
5CF4: 7100091F  cmp  w8, #2
5CF8: 540000E0  b.eq 0x5D14
5CFC: 7100051F  cmp  w8, #1
5D00: 540000C1  b.ne 0x5D18
5D04: 17FFF0C1  b    0x2008
5D08: 2A1F03E0  mov  w0, wzr
5D0C: D65F03C0  ret
5D10: 17FFF1A3  b    0x239C
5D14: 17FFF209  b    0x2538
```

显示对象也在两者相同的位置，例如 0x1444F 为 `disp_cc_mdss_ahb_clk`，0x16509 为 `disp_cc_mdss_core_gdsc`。本次精确复现 pong 的列表 disable 调用抑制，不声称已还原所有 MDSS 寄存器写入与运行时属性列表内容。

注意：NOP 不会主动设置 W0=SUCCESS；BFF0 已把上下文指针载入 X0，故 C000 之后可能进入非致命错误日志路径。这是 pong 现有补丁的原样语义，不擅自改成 MOV W0,#0 或顺便修改分支。

## SHA-256

| 文件 | SHA-256 |
|---|---|
| pong TzDxeLA.patched.efi | 000632cdc8bac54f14669e803650f905b1388e7e64004c40b2b433704c3f1836 |
| thor TzDxeLA 输入 | 7c7281b15b64a47ec9e112ee3a397fca8dc45d74714f51ebc81edc357c47bbd9 |
| thor TzDxeLA 预期输出 | c263642672ee0c287bc7caf5f3dcae99a6d422ef799d02320683e7271e441b08 |
| pong ClockDxe.patched.efi | c0f5306563278b730d6e55cc305487ec951e5714beb7761149fe64f58a9fbd82 |
| thor ClockDxe 输入 | f855406a63e4254695c0178036f5be5780aa78df52a7fb69fff6e9bf88ffb732 |
| thor ClockDxe 预期输出 | a45d32e7a5a3e5f07d6002eaf6f3fac8ad18796154fb3df5daf3ebcbcdb51cb8 |

## PE checksum

**本次不需要修改 CheckSum 字段**：thor 输入和 pong 已补丁参考都将 0xEB0 保持为零；常规 UEFI PE/COFF 加载不强制验证此字段。脚本保留零，以保证只应用已确认的语义补丁。若外部打包/校验流程另有严格要求，再独立重算；修改 CheckSum 不能修复任何加密签名。

## 脚本与使用

脚本：`E:/IOS/thor-uefi-full/analysis/patch_thor_vendor.py`

参数：`{tz,clock} INPUT NEW_OUTPUT [--dry-run]`。

- 完整输入 SHA-256、文件大小和旧字节全部匹配才构造输出；另验证预期输出 SHA-256。
- 只接受分析目录下的新输出路径，禁止原位修改，使用 `xb` 拒绝覆盖任何已有文件。
- 默认保留 PE checksum=0；没有自动搜索/模糊匹配补丁。
- 将已经打过补丁的文件再次输入会因 SHA 不匹配拒绝。

PowerShell 示例（这里只提供命令，未执行实际输出）：

```powershell
$root = '\\wsl.localhost\Ubuntu-24.04\home\thorbuild\hk\Mu-Silicium\Binaries\thor\QcomPkg\Drivers'
$analysis = 'E:\IOS\thor-uefi-full\analysis'
python "$analysis\patch_thor_vendor.py" tz "$root\TzDxe\TzDxeLA.patched.efi" "$analysis\TzDxeLA.thor-fixed.efi" --dry-run
python "$analysis\patch_thor_vendor.py" clock "$root\ClockDxe\ClockDxe.patched.efi" "$analysis\ClockDxe.thor-fixed.efi" --dry-run
```

需要实际生成新文件时由用户移除 `--dry-run`；不要覆盖仓库内原始输入。

## 已验证 / 未验证

已实际执行：四份 PE 反汇编；两处旧/新字节检查；完整输入哈希；补丁输出的内存哈希；两项 CLI dry-run；错误 SHA、截断输入、重复补丁、旧字节错误、禁止原位/目录外输出等拒绝路径；Clock 相关完整函数的逐字节对应；最后重新读取确认 thor 原输入 SHA 未变。

仅在分析目录生成脚本、报告、反汇编及 Python 导入缓存。没有生成已补丁 EFI 输出，没有更改项目源码/厂商原件，没有构建、刷机或设备操作。尚未验证显示持续刷新、能否到 BDS，以及 TzDxeLA 是否就是目前真实停机点。
