# thor ST FTS 触控：HakiOS/XNU polled SPI 实现规格

## 0. 可直接据此编码的结论

目标是**STMicroelectronics FTS（FTM5家族）**，不是现有 `hakios.goodix.c` 中的FocalTech FT3680；**不能复用其C0/C1、CRC-Kermit、寄存器01触摸报告协议**。

首版路线：复用GENI FIFO/RPMh/TLMM框架，改成wrap0 SE4（`0x00990000`）；打开`ldoc2=1.8V`、`ldoc9=3.3V`；GPIO20低有效reset，GPIO21低有效FIFO通知；SPI mode0、8位/MSB-first、CS0低有效；读事务每次**一个dummy byte**。正常固件执行 `A0 00 01` 后，轮询 `87` 的8字节事件即可取得坐标；不需要Android THP用户态算法。

**必须注意的差异：**

- SPI FIFO READONE和READALL都为 **87**，86是本源码的I²C分支。
- 本Xiaomi源码启用 **SALIXP，期望DCHIP ID为36 40**；36 48是ALIX分支，不能未经验证就写死为thor唯一ID。
- super-resolution直接按两个LE16解析X/Y；不是旧12位打包。按14400/32000归一化，**不要先除10丢精度**。
- `fts_enableInterrupt()`只调用Linux `enable_irq()`，没有发送芯片使能命令；XNU纯poll不需要移植Linux/GIC IRQ注册。
- 正常固件驻留Flash。最小触控驱动**不应包含自动刷写、panel/CX重新校准或每次启动下载FW**。

以上是源代码/DT层面的实现规格，不是已上机验证的触控结果。**未取得thor Android T精确驱动快照及L1固件文件，实际芯片ID、Flash中固件种类/版本、GENI当前SPI固件和电气时序均需只读取证确认。**

## 1. 来源、固定版本及引用方式

### 1.1 来源边界

已查询MiCode官方仓库公开分支：未找到`thor*`独立分支；找到共享平台的`mayfly-s-oss`，固定commit：

`fa4513e61931e11a59e3f177ae590d4e090d7229`

该树提供ST厂商版权的 `drivers/input/touchscreen/fts_spi/fts_lib/{ftsIO,ftsCore,ftsFlash}.c`，包括SPI、SALIXP、THP相关代码，以及Cape/SM8475 pinctrl和waipio/Cape GCC。**这是共享平台Android S源码，不冒充已确认thor Android T的逐字对应源码。** 板级连接/供电/分辨率以给定`thor-stock.dts`为准；GPIO布局再用Cape头文件核对，时钟再与Linux v6.1 `gcc-sm8450.c`交叉核对。

源码快照：`E:/IOS/thor-uefi-full/analysis/thor-fts-sources/`。`manifest.json`记录每文件URL、SHA256、字节和行数。没有执行下载的源码。

### 1.2 引用别名

`[别名:起始行-结束行]`对应下列文件，行号为保存的原始源码行号：

| 别名 | 文件 |
|---|---|
| DT | `E:/IOS/thor-uefi-full/analysis/thor-stock.dts` |
| G | `E:/IOS/hakios-thor/drivers/input/hakios.goodix.c` |
| C | `xiaomi/drivers/input/touchscreen/fts_spi/fts.c` |
| FTH | 同目录`fts.h` |
| H | 同目录`fts_lib/ftsHardware.h` |
| SW | `fts_lib/ftsSoftware.h` |
| IO | `fts_lib/ftsIO.c` |
| CORE | `fts_lib/ftsCore.c` |
| TOOL | `fts_lib/ftsTool.c` |
| FL | `fts_lib/ftsFlash.c` |
| FH | `fts_lib/ftsFlash.h` |
| TIME | `fts_lib/ftsTime.h` |
| GCC | `xiaomi/drivers/clk/qcom/gcc-waipio.c` |
| CLOCK | `linux/drivers/clk/qcom/gcc-sm8450.c`（Linux v6.1） |
| RCG | `xiaomi/drivers/clk/qcom/clk-rcg2.c` |
| PIN | `xiaomi/drivers/pinctrl/qcom/pinctrl-cape.h` |
| SPI | `xiaomi/drivers/spi/spi-geni-qcom.c` |
| RSC | `xiaomi/drivers/soc/qcom/rpmh-rsc.c` |
| REG | `xiaomi/drivers/regulator/rpmh-regulator.c` |

除DT/G外，路径均相对`thor-fts-sources/`。在线原文：

- [Xiaomi ST driver](https://github.com/MiCode/Xiaomi_Kernel_OpenSource/blob/fa4513e61931e11a59e3f177ae590d4e090d7229/drivers/input/touchscreen/fts_spi/fts.c)
- [Xiaomi ftsHardware.h](https://github.com/MiCode/Xiaomi_Kernel_OpenSource/blob/fa4513e61931e11a59e3f177ae590d4e090d7229/drivers/input/touchscreen/fts_spi/fts_lib/ftsHardware.h)
- [SM8450 GCC](https://github.com/torvalds/linux/blob/v6.1/drivers/clk/qcom/gcc-sm8450.c)
- [Cape GPIO layout](https://github.com/MiCode/Xiaomi_Kernel_OpenSource/blob/fa4513e61931e11a59e3f177ae590d4e090d7229/drivers/pinctrl/qcom/pinctrl-cape.h)

本文十六进制均明确标`0x`或使用空格分隔的wire bytes；延迟/频率/长度按十进制。

## 2. 板级常量、供电与GPIO

### 2.1 地址/连接

```c
#define THOR_SPI_SE_PHYS       0x00990000UL
#define THOR_SPI_SE_SIZE       0x00004000UL
#define THOR_QUP0_COMMON_PHYS  0x009C0000UL
#define THOR_GCC_PHYS          0x00100000UL
#define THOR_GCC_MAP_SIZE      0x00100000UL /* 至少覆盖+0x62008；旧0x60000不够 */
#define THOR_TLMM_GPIO_BASE    0x0F100000UL
#define THOR_GPIO_CFG(n)       (THOR_TLMM_GPIO_BASE + 0x1000UL*(n))
#define THOR_GPIO_IO(n)        (THOR_GPIO_CFG(n) + 4)
#define THOR_TS_RESET          20
#define THOR_TS_IRQ            21
#define THOR_SPI_PIN_FIRST     16 /* 16,17,18,19 */
#define THOR_SPI_MUX_FUNCTION  1  /* qup4是这四个pin的第1个alternate function */
```

SPI节点和clocks来自[DT:13146-13234]；wrapper来自[DT:12804-12820]。GCC完整DT窗口为`0x00100000/0x1F4200`，兼容`qcom,cape-gcc`，[DT:788-800]。

**TLMM偏移不能漏算：** DT pinctrl窗口起点是`0x0F000000`，但Cape `REG_BASE=0x100000`，所以GPIO寄存器有效基址是`0x0F100000`。`CFG(n)=0x0F100000+n*0x1000`，不是`0x0F000000+n*0x1000`。[DT:1347-1357] [PIN:13-49]

GPIO20 CFG/IO为`0x0F114000/0x0F114004`；GPIO21为`0x0F115000/0x0F115004`。

### 2.2 供电精确映射

| 触控属性 | phandle | 实际regulator | cmd-db ID | 电压 |
|---|---:|---|---|---|
| vdd / bus | 0x301 | PM8350C LDO2 | `ldoc2` | 初始/最小1800000µV，最大1980000µV；首版投1800mV |
| avdd / power | 0x308 | PM8350C LDO9 | `ldoc9` | 固定3300000µV；投3300mV |

证据：[DT:6151-6169] [DT:6277-6295] [DT:13174-13182]。**两者都是RPMh LDO，不是GPIO开关；不要沿用redwood的PIN_AVDD=107，也不是USB repeater的ldob2。**

用cmd-db查找，不硬编码RPMh资源地址：数据库`0x80860000/0x20000`。[DT:70-75]

```c
io_base = rpmh_address("ldoc2");
ana_base = rpmh_address("ldoc9");
// 验证非0、VRM accelerator类型；每个resource：
// +0: voltage(mV), +4: enable(0/1), +8: mode
// PMIC5 LDO HPM mode = 7
```

VRM索引及PMIC5 HPM值见[REG:90-101] [REG:280-285] [REG:357-372]；现有可复用框架在[G:122-270]。

建议各发一组Voltage/Mode/Enable（例如`base+0=1800, base+8=7, base+4=1`），完整检查TCS完成及错误。先VDD，再AVDD；正常接管仅持有enable vote，不为“重试SPI”反复关电。未证明它们只供应触控，不能随意撤票影响别的外设。

### 2.3 pinctrl

| phandle | 配置 | 规格 |
|---|---|---|
| 0xD8 | SE4 SPI active | GPIO16–19，function `qup4`，6mA，bias-disable |
| 0x581 | mi_ts_active | GPIO21/20，GPIO function0，8mA，pull-up |
| 0x2F0 | reset suspend | GPIO20，GPIO function0，2mA，pull-down |
| 0x2F1 | IRQ suspend | GPIO21，GPIO function0，2mA，pull-down |

[DT:2916-2933] [DT:4341-4378] [DT:5323-5340]。GPIO16–19对应mux selector1由[PIN:1642-1651]核对。**DT只列四个SPI引脚，不给MISO/MOSI的信号名；本规格不把未经核对的bitbang线序当成事实。使用GENI时四根全部设qup4即可。**

Cape GPIO位：[1:0]pull、[5:2]mux、[8:6]drive、bit9 OE、IO.bit0输入、IO.bit1输出。[PIN:33-49]

可编码的配置低10位（RMW保留更高的ownership/egpio等位）：

- GPIO16–19：`0x084`（function1、6mA、无pull、GPIO OE=0，由外设控制）。
- GPIO21：`0x0C3`（function0、8mA、pull-up、input）。
- GPIO20：`0x2C3`（function0、8mA、pull-up、output）；先写输出锁存低，再开OE，避免毛刺；解除reset时置IO.bit1。

`0x2008`的IRQ flags是低电平触发`0x8`加ONESHOT `0x2000`，**不是下降沿**。源注释明确FIFO有事件时IRQ变低。[C:4780-4790] GPIO20 DT flags=0也不能据此推断reset高有效；实际驱动一直以0断言、1释放。[CORE:99-118]

## 3. SPI wire协议：精确字节、dummy和CS

### 3.1 固定参数

- CPOL=0、CPHA=0，即SPI_MODE_0。
- 4-wire、8 bits/word、MSB-first、CS0 active-low。
- 上限12000000Hz；首读建议1MHz目标（用19.2MHz源实际会是960kHz），成功后升至9.6MHz等不超过12MHz的可实现速率。
- 每个事务结束前vendor保留CS low 10µs（`SPI_DELAY_CS=10`）；command和read阶段**不能分成会升CS的两个事务**。

[H:45-57] [C:8585-8610] [IO:205-266]。

`fts_writeRead()`把TX命令和RX阶段放在同一个spi_message，transfer的`cs_change`为0。读RX阶段比数据多1字节，并丢弃第1字节。[IO:205-266] [IO:687-752]

**以下DUMMY发送00是XNU实现选择**：vendor RX阶段tx_buf=NULL，具体MOSI填充值由controller处理；接收dummy必须丢弃，其值不应被校验。此协议没有FocalTech的3 dummy/CRC包尾。一次最大32事件的原始FIFO帧长258字节（opcode1+dummy1+payload256），TX/RX缓冲各至少258字节；按vendor先读1个再读remaining时，第二帧最多250字节。

### 3.2 单一full-duplex API实现的帧

若复用`spi_transfer(tx,rx,total)`，把命令、dummy和读时钟拼成**一个连续CS帧**：

| 操作 | 完整MOSI字节 | 有效MISO起点 |
|---|---|---|
| HW读32-bit地址A、N字节 | `FB A31:24 A23:16 A15:8 A7:0 00 [00 × N]` | `rx+6`，N字节 |
| HW写32-bit地址A | `FA A31:24 A23:16 A15:8 A7:0 [payload]` | 不使用 |
| framebuffer读16-bit地址A | `A7 A15:8 A7:0 00 [00 × N]` | `rx+4` |
| framebuffer写16-bit地址A | `A6 A15:8 A7:0 [payload]` | 不使用 |
| FIFO读一个8字节事件 | `87 00 00 00 00 00 00 00 00 00`（10字节） | `rx+2`，8字节 |
| FIFO读K个事件 | `87 00 [00 × (8*K)]` | `rx+2`，8*K字节 |
| 普通FW命令 | 原命令字节直接TX，无地址前缀/额外dummy | 不使用 |

**地址大端，坐标/版本数据通常小端。** [H:128-176] [IO:626-752] [TOOL:141-145]

literal例子：

```text
读DCHIP ID：  FB 20 00 00 00 00 00 00
               \___addr___/  D  \data clocks/
rx[6],rx[7] = 芯片ID两字节（不是把dummy算成ID）

读FW version：FB 20 00 00 04 00 00 00
FW = rx[6] | (rx[7]<<8)

HW system reset：FA 20 00 00 24 81
Sense ON：       A0 00 01
Sense OFF：      A0 00 00
FIFO flush：     A4 00 01
FW soft reset：  A4 00 00（可选；最初探测优先GPIO/HW reset）
```

不是`A5` sense-on：本版本的扫描命令是A0；A5在库中另用作frame数据header signature（`ftsCompensation.h:34`），不能混成命令。[SW:56-75] [SW:175-193] [CORE:338-354]

普通system command是`A4 subcmd settings...`。`writeSysCmd`一般通过`fts_writeFwCmd`等待echo，例如flush对应`43 01 A4 00 01 ...`的状态事件；echo不一定紧挨着命令，可夹有其他事件。Sense ON使用普通write，不应强制等待同样echo。[CORE:289-318] [CORE:410-442] [IO:479-538] [TOOL:92-106]

### 3.3 GENI CS控制：旧函数需要审查，不能只换SE地址

当前Goodix传输函数单次`M_CMD0=(3<<27)`，但没有显式10µs结束前保持；初始化还写`SPI_TRANS_CFG &= ~2u`。[G:451-466] [G:516-559]

**本次vendor GENI定义CS_TOGGLE为bit0，不是bit1**。vendor实际数据命令由TX_ONLY=1、RX_ONLY=2按或组合，full-duplex为3；头部还有未被这条setup路径使用的SPI_TX_RX=7，不要仅见宏7就盲改。[SPI:34-63] [SPI:520-544]

可直接实施的polled transaction方案（需检查每个command完成/错误，失败时cancel/abort再安全释放CS）：

1. SPI_TRANS_CFG `+0x25C`清bit0；DEMUX_SEL `+0x250`选0，OUTPUT_INV `+0x24C`为低有效。
2. 发`SPI_CS_ASSERT=8`：M_CMD0=`0x40000000`，poll DONE。
3. 设置TX/RX长度；发full-duplex3并带FRAGMENTATION(bit2)：M_CMD0=`0x18000004`，按现有FIFO循环发送/读取整帧。
4. 数据完成、RX已排净后，保持CS低再delay10µs。
5. 发`SPI_CS_DEASSERT=9`：M_CMD0=`0x48000000`，poll DONE。

这是将vendor的`set_cs`和fragment参数改成poll方式，不需要GIC IRQ。[SPI:190-225] [SPI:520-544] 不能用“函数返回后再sleep10µs”代替保持CS低，如果硬件已自动撤CS，那只是拉高后的空闲时间。

本方案是可编码移植方案，未实测当前XBL留下的GENI SPI firmware是否与该命令集完全一致。先检查GENI_FW_REVISION_RO协议字段为SPI=1、FIFO接口未禁用，失败就停，不伪造DONE/强改protocol ID；SPI SE firmware装载不在本规格的最小触控路径内。[G:419-447]

## 4. 上电/reset/ID/FW验证

### 4.1 从真正power-off启动

源cold probe流程为GPIO20/21先输出低 → VDD enable → AVDD enable →等3ms → GPIO21改input、GPIO20拉高 → 后续fts_system_reset再拉低10ms/释放并poll READY。[C:7388-7433] [C:8650-8695] [CORE:99-125]

源power-cycle提供更保守时序：VDD on →1ms →AVDD on →1ms →5ms →10ms →reset高。[C:5417-5456]

**推荐首版实现（避免依赖任何Flash更新）：**

1. 确认没有另一触控驱动使用SE4/这些GPIO；先将GPIO20锁存低并设output。GPIO21设input；只有确认芯片实际断电时才考虑镜像源码的“暂时output low”，对已经运行的芯片不要随便驱动IRQ线。
2. 投ldoc2=1800mV/HPM/on，确认TCS完成，等1ms。
3. 投ldoc9=3300mV/HPM/on，确认完成，等1ms，再等5ms+10ms；GPIO20仍保持低。
4. 确认SPI pins已设qup4、clocks稳定、SE FIFO初始化、CPOL=0且CS为deasserted高电平；GPIO21 input/pull-up，然后才释放GPIO20。SPI/clocks准备也可在步骤2前、reset保持低时完成，不能在释放后让CS悬空。
5. 每2ms读一个FIFO event，最多100ms，找到完整第一字节03（CONTROLLER_READY）；记录F3错误事件，不把全00/FF当成功。
6. 必要时再作一次GPIO reset：低10ms→高→最多100ms poll READY；源最多retry3次。用独立计时/次数上限，不做无限重试。
7. 读DCHIP ID、FW version及可选SysInfo；正常才sense-on。

时序依据是此源代码，不代表已获得芯片datasheet规定的所有硬件最小值。对ABL已供电交接，先维持rail vote，正常reset即可，不先关共享rail来模拟cold boot。

### 4.2 HW寄存器reset

地址`0x20000024`，值81，wire：`FA 20 00 00 24 81`。[H:189-195]

GPIO存在时源码优先GPIO reset，不会每次再发送这个HW reset；两者是替代路径。释放后不是只等固定延迟就判定成功，而是poll READY；`GENERAL_TIMEOUT=100ms`、poll resolution2ms。[CORE:99-125] [TIME:30-31]

### 4.3 ID和version

`DCHIP_ID @0x20000000`，`FW_VER @0x20000004`，各读2字节。[H:204-205] [FL:59-90]

当前源码明确`#define SALIXP`，其ID是**36 40**；其他条件分支：ALIX=36 48、WALNUT=36 50、默认=36 39。[H:25-39]

**实现策略：读出原始ID并按variant分类；不把“举例36 48”硬编码成唯一成功。** 按此共享源码预期thor为SALIXP，但未实测；若实际是36 48，须按ALIX硬件定义复核后续fallback寄存器，不能继续假装与SALIXP完全相同。

FW version用LE16；00 00、FF FF或无READY要报告“正常FW未确认”，不能仅ID对就认为有可用坐标固件。

可选SysInfo：reset后已自动载入framebuffer0；读`A7 00 00 D [208字节]`，数据header通常`A5 01`，FW_VER在数据offset16/17（不含SPI dummy），config version在20/21。源码逐字段解析可核验芯片/分辨率/外部release。[CORE:498-604] [CORE:606-634] `SYS_INFO_SIZE=208`见`ftsCore.h:50`。初版只做自动载入后的读，避免先实现A4 LOAD_DATA的同步frame counter握手。

### 4.4 无正常FW时的SPI3默认模式陷阱

vendor说明：**没有FW运行时芯片默认SPI3-wire**；因此4-wire读不到ID未必只是接线/GENI失败。[C:5246-5255]

源码仅在reset失败后调用`fts_spi4_mode_set()`；对SALIXP，该函数依次写：

```text
FA 20 00 00 32 10    GPIO_DIRECTION
FA 20 00 00 34 02    GPIO_PULLUP
FA 20 00 00 3E 07    GPIO_CONFIG_REG3（SALIXP；ALIX这里是70）
FA 20 00 00 3D 30    GPIO_CONFIG_REG0
FA 20 00 00 2D 02    ICR SPI4_MASK
```

然后等1ms、每次等10ms读ID、最多3次。[C:5252-5315] [C:5335-5366]

这是**variant相关的fallback，不是正常每次启动必须写的初始化**；不能不区分SALIXP/ALIX就当通用修复，也不能因ID读到了就自动刷FW。如果确实无正常FW，只改SPI4仍不会凭空获得手指事件。

## 5. NORMAL扫描、IRQ、FIFO及坐标上报

### 5.1 最小命令序列

ID/READY/版本确认后：

```text
可选：A0 00 00           stop sensing
可选：A4 00 01           flush FIFO，并消费其echo；只在开始/显式恢复时用
必需：A0 00 01           ACTIVE sense on
之后：循环读87 FIFO，处理8字节事件
```

源码正常`fts_mode_handler`用ACTIVE/01，不是FF THP测试扫描；FOD构建还执行一次ACTIVE/00→等50ms→ACTIVE/01。[C:5674-5697] [C:5471-5490]（50ms宏在`ftsTest.h:33`）。纯触控首版无需复制gesture/FOD/charger/game-mode配置，也不应执行full panel init/保存Flash。

**IRQ相关区分：**

- `fts_enableInterrupt/disableInterrupt`仅Linux host IRQ计数与enable_irq/disable_irq。[CORE:779-859] XNU polled实现可以不移植它们。
- 头文件另有FW Interrupt Control命令`SYS_CMD_INT=01`及`IER @0x20000029`、enable41/disable00；但当前正常启动调用链**没有用它们使能**。[SW:175-181] [H:57-60] [H:200-205]
- `FA 20 00 00 29 41`是按头文件可明确拼出的IER写包；**不是本次已验证必需的启动步骤**。
- 常见候选`A4 01 01`/`A4 01 00`分别按FW interrupt control+通用enable/disable参数推导，当前源码没有给出正常启动实际发送的证据。不要作为首版必需命令，更不能把CPU不开IRQ与芯片FIFO不产事件画等号。

先直接poll FIFO；IRQ保持高但FIFO已有有效数据时，先检查GPIO/固件IRQ配置，而不是宣布没有触摸。

### 5.2 Poll与消费算法

GPIO21 IO.bit0=0表示FIFO通知有效。推荐工作线程默认每2ms轮询；可先以现有8ms框架试单指，但FIFO仅32事件，多指/高report-rate时8ms不保证不溢出。

正常批处理完全照vendor：[C:4780-4790] [C:4837-4883]

```c
if (!gpio_get(21) || watchdog_probe_due()) {
    uint8_t event[8];
    read_fifo(event, 8);             // TX87，RX一个dummy+8字节
    if (event[0] == 0) return;       // EMPTY，不是“全部手指抬起”
    unsigned remaining = event[7] & 0x1f;
    handle_event(event);
    remaining = MIN(remaining, 31);
    if (remaining) {
        read_fifo(batch, remaining * 8); // 新事务自己的一个dummy
        for (...) handle_event(batch + 8*i);
    }
    // 若IRQ仍低可再取一批，但限制每轮事件/时间预算。
}
```

每8字节事件的byte7低5位是剩余数，不包含当前事件；高位不是长度。下一次burst只有一个dummy，**不是每8字节都插dummy**。FIFO深度32、event size8。[H:128-136]

读操作会pop FIFO；无额外“ACK清IRQ”命令。停止常态扫描后可以显式A4 00 01 flush，但每次poll后flush会丢触摸/UP，禁止这样做。启动阶段不只靠IRQ判断READY，应有界主动读87。

### 5.3 NORMAL触摸事件格式

源码先用`event[0] >> 4`分派。因此不能只比较完整byte0是否等于13/23/33；低位可能还带触点面积信息。[C:4867-4881] [C:3805-3822]

| byte | 含义 |
|---:|---|
| 0高4位 | 1=enter，2=motion，3=leave；基准完整event IDs为13/23/33 |
| 1高4位 | touch ID，合法0..9（`TOUCH_ID_MAX=10`） |
| 1低4位 | touch type：1 finger、2 glove、3 stylus、4 palm、5 hover、0 invalid |
| 2/3 | super-resolution X，LE16 |
| 4/5 | super-resolution Y，LE16 |
| 6 | 旧模式面积等信息；初版不用 |
| 7低5位 | FIFO events remaining |

[SW:273-283] [SW:364-369] [FTH:131-131] [C:3805-3822]

thor有`fts,support-super-resolution=1`，对应：

```c
unsigned id   = e[1] >> 4;
unsigned type = e[1] & 0x0f;
unsigned kind = e[0] >> 4;
uint32_t x = e[2] | ((uint32_t)e[3] << 8);
uint32_t y = e[4] | ((uint32_t)e[5] << 8);
x = MIN(x, 14400u);
y = MIN(y, 32000u);
uint16_t nx = (uint16_t)(((uint64_t)x * 65535u) / 14400u);
uint16_t ny = (uint16_t)(((uint64_t)y * 65535u) / 32000u);
```

乘法用64位。14400×32000是10倍的逻辑触控范围，对应1440×3200面板；不先除10，直接归一化保留subpixel精度。source DT没有swap-x/swap-y；首版不加旋转或翻转，若实测方向不对再作为显式配置。上界采用source的“>=max则clamp为max”语义。[C:3809-3839] [DT:13188-13203]

可直接用于parser单元测试的8字节向量（不是设备采样）：

```text
13 01 20 1C 80 3E 00 00 -> enter, id0, finger, (7200,16000) -> (32767,32767)
23 01 20 1C 80 3E 00 00 -> motion，同slot
33 01 00 00 00 00 00 00 -> leave id0，UP使用缓存坐标
13 91 40 38 00 7D 00 00 -> enter id9，(14400,32000) -> (65535,65535)
1F 01 20 1C 80 3E 00 00 -> 仍按高4位分派enter；不能仅识别完整13
```

**旧非super格式仅作兼容，不应用于thor当前配置：**

```c
x = e[2] | ((e[3] & 0x0f) << 8);
y = (e[4] << 4) | (e[3] >> 4);
```

范围应同时改为对应普通FW的1440×3200，不可只换parser而继续用10倍分母。

### 5.4 hakios_touch_post与slot生命周期

保持`active[10]`和最后一次归一化坐标：

- enter/motion：id合法、type至少为finger（首版可接受glove；palm/hover/stylus按策略忽略），active=false发DOWN，否则发MOVE，更新active/lastXY。
- leave：按id清active、发UP，**UP沿用保存的最后坐标**；不要盲用leave payload按enter布局再解析。无active的leave可忽略。
- event00：仅FIFO空，**不能发所有UP**，这是delta事件流，不是Goodix snapshot。
- READY03或显式重置/不可恢复错误：对所有active发UP、清slot，再重启NORMAL sense。
- error F3/status43/user-report53：分类记录，不当手指；丢包/错误不能自动触发Flash重烧。

接口：`hakios_touch_post(HAKIOS_TOUCH_DOWN/MOVE/UP, id, nx, ny)`；沿用现有[G:820-852]的调用契约。控制器最多10指的边界来自[FTH:131-131]。离开处理原理见[C:3943-4063]。

## 6. THP与固件风险：能跳过什么，不能保证什么

1. DT同时提供normal `st_fts_l1.ftb`和`st_fts_l1_thp.ftb`，但当前节点没有给出“必须THP运行”的布尔属性。当前vendor normal IRQ handler直接解析/上报坐标，说明存在无需host算法的NORMAL路径。
2. 源header定义TOUCH_THP_SUPPORT/TOUCH_THP_FW，同时struct带thp字段；但此快照`thp_fw_name`只是DT读取，正常`fts_get_config()`根据vendor/配置选择`fts,cfg_0`的普通fw-name，**未找到正常probe自动改选thp-fw-name的调用链**。[FTH:59-60] [C:4899-4930] [C:7848-7853]
3. 不能由此证明设备Flash目前一定是normal。**reset不会把THP固件自动变成normal固件。** 若实际Flash是坐标不可用的THP版本，仅发sense-on未必足够；需要正确L1 normal固件或该固件专用mode命令，后者本次未确认，不能杜撰一个“退出THP”字节。
4. `FW_UPDATE_ON_PROBE`会每次进入更新检查，`request_firmware`读取文件到host RAM不等于把FW每次下载到controller RAM。[FTH:65-70] [C:8925-8939] [FL:99-149]
5. 真正更新函数会hold M3、unlock/erase Flash、fillFlash(code/config/CX)、reset并验证release，这是**非易失Flash烧写**。[FL:1010-1136]
6. 注释称“仅较新版本更新”，但实际`flash_burn(force=0)`比较8字节externalRelease：**完全相同才skip，任一不同就goto start**，不是严格大于比较。CRC/force也可触发写入。[FL:979-1006] [C:4990-5033]
7. 已有正常Flash、READY和FW版本正确时，XNU首版**跳过全部更新检查和刷写**，直接sense-on；不需要每次启动上传firmware。
8. 若真无FW/CRC坏且无法出坐标，不能仅靠init替代固件。应先取得匹配thor/vendor38/variant的normal FTB，并保留panel/CX数据；**不建议首版XNU驱动自行实现恢复刷写**。

### 文件究竟多大

**未取得实际`st_fts_l1.ftb`/THP FTB，因此其准确字节数和SHA未验证。** 给定两个workspace中未找到这些文件；公开内核源也未提供可确认的L1 blob。不能把文件名转换成一个猜测大小。

FTB parser支持验证：little-endian signature`0xAA55AA55`（文件开头55 AA 55 AA）、FTB版本1、chip bytes在offset8/9、section lengths在44/48/52/56；本版检查`file_size = 64 + 4 + sum(sec0..sec3)`。[FL:381-495] SALIXP定义48个4KiB Flash页，约192KiB，只是布局容量，**不等于L1文件长度**。[H:91-100] [FH:58-58]

仓库`fts_fw.h`示例数组为**100476字节、芯片36 39**（首部），不是SALIXP36 40，且FW_H_FILE默认未启用。**不要为凑一个可下载FW而使用它，也不要把其大小称为thor固件大小。** `fts_fw.h:9-14`、[FTH:66-70]。

## 7. SM8450/SM8475 GCC：精确vote/CBCR/RCG/DFS

所有下表offset相对GCC `0x00100000`。Xiaomi Cape/waipio与Linux SM8450定义一致：[GCC:2636-2663] [GCC:2734-2753] [GCC:3110-3139] [CLOCK:1886-1912] [CLOCK:1984-2004] [CLOCK:2360-2389]。

| clock | halt/CBCR offset | AP vote reg | bit |
|---|---:|---:|---:|
| wrap0 m_ahb | 0x27004 | 0x62008 | 6 |
| wrap0 s_ahb | 0x27008 | 0x62008 | 7 |
| wrap0 core | 0x33000 | 0x62008 | 8 |
| wrap0 core_2x | 0x3300C | 0x62008 | 9 |
| wrap0 S4 | 0x274DC | 0x62008 | 14 |

```c
#define GCC_QUP0_VOTE          0x62008
#define VOTE_QUP0_M_AHB        (1u << 6)
#define VOTE_QUP0_S_AHB        (1u << 7)
#define VOTE_QUP0_CORE         (1u << 8)
#define VOTE_QUP0_CORE_2X      (1u << 9)
#define VOTE_QUP0_S4           (1u << 14)
#define VOTE_QUP0_TOUCH_ALL    0x000043C0u
#define GCC_QUP0_M_AHB_CBCR    0x27004
#define GCC_QUP0_S_AHB_CBCR    0x27008
#define GCC_QUP0_CORE_CBCR     0x33000
#define GCC_QUP0_CORE_2X_CBCR  0x3300C
#define GCC_QUP0_S4_CBCR       0x274DC
#define GCC_QUP0_S4_CMD        0x274E4
#define GCC_QUP0_S4_CFG        0x274E8
#define GCC_QUP0_S4_M          0x274EC
#define GCC_QUP0_S4_N          0x274F0
#define GCC_QUP0_S4_D          0x274F4
#define GCC_QUP0_S4_DFSR       0x274F8
#define GCC_QUP0_S4_PERF_CFG(l) (0x27500 + 4*(l))
#define GCC_QUP0_S4_PERF_M(l)   (0x27540 + 4*(l))
#define GCC_QUP0_S4_PERF_N(l)   (0x27580 + 4*(l))
```

RCG CMD基址证据：[GCC:907-915] [CLOCK:558-565]；相对CFG/M/N/D/DFS offsets：[RCG:26-59]。主时钟ID94=`0x5E`，m_ahb134=`0x86`、s_ahb135=`0x87`，与DT完全匹配；core_2x84、core85。[DT:13154-13156] `qcom,gcc-waipio.h:96-107,146-147`。

### 7.1 可移植的时钟开启策略

- RMW `GCC+0x62008`，OR上述bit，保留其他clock votes；不沿用redwood的`+0x52008`及18..27位。
- CBCR bit31=CLK_OFF；有界等待对应clocks off位清零，不把给vote寄存器写1当完成。
- m/s AHB另有HWCG bit1；按已有状态保留，若仿Linux策略设置也仅RMW该位，不能覆盖整个CBCR。[CLOCK:2360-2389]
- **GCC映射至少到+0x6200B**；现有GCC_SIZE=0x60000覆盖不了新vote地址。

DFS未开（DFSR.bit0=0）时可沿用已有安全XO路径：

```text
CFG = (old & ~0x371F) | 1
CMD |= 1；有限等待UPDATE(bit0)清零
source_hz = 19200000，GENI CLK_SEL=0
```

CFG source select bits[10:8]，divider HID[4:0]，mode[13:12]；source0=XO、1=GPLL0 main、6=GPLL0 even。[RCG:35-42] [GCC:251-260]。HID1表示不分频。不要修改其他引擎、强制关闭DFS或凭旧SoC的CLK选择值重编PLL。

DFS已开时读取8组PERF_CFG/M/N，复用原driver的选择/计算逻辑，但替换所有S4 offsets。parent select1/6的常用600/300MHz假设应核对当前PLL配置；不可将未测PLL频率当事实。优先选择已知XO条目，否则记录rate来源再使用。

GENI的`+0x07C CLK_SEL`选PERF level，`+0x048 SER_M_CLK_CFG`为`(ceil(source_hz/request_hz)<<4)|1`。用19.2MHz源时，目标1MHz得960kHz，目标12MHz得9.6MHz；不为凑12MHz超频。[G:294-350] [G:463-467] [SPI:250-279]

## 8. Apps RSC DRV2/TCS：不能照搬redwood基址

```c
#define CMD_DB_PHYS       0x80860000UL
#define CMD_DB_SIZE       0x00020000UL
#define APPS_RSC_DRV2     0x17A20000UL
#define APPS_RSC_MAP_SIZE 0x00010000UL
#define APPS_TCS_BASE     0x17A20D00UL
#define TCS_STRIDE        0x2A0u   /* 672 bytes */
#define TCS_CMD_STRIDE    0x14u    /* 20 bytes */
```

DT给出DRV0/1/2/3分别17A00000/17A10000/17A20000/17A30000，`drv-id=2`、`tcs-offset=D00`。[DT:5766-5774] 源实际按drv-id取对应reg-names窗口，不是一直用节点名的DRV0地址。[RSC:1235-1258]

寄存器：[RSC:41-96]

```text
公共（相对TCS_BASE，不能再加tcs_id stride）：
  IRQ_ENABLE 00，IRQ_STATUS 04，IRQ_CLEAR 08
每TCS（相对TCS_BASE + tcs_id*2A0）：
  WAIT_FOR_COMPLETION 10，CONTROL 14，STATUS 18，CMD_ENABLE 1C
  CMD[n].MSGID 30+n*14，ADDR 34+n*14，DATA 38+n*14
  CMD[n].STATUS 3C+n*14，RESP 40+n*14
CONTROL: enable bit16，trigger bit24
MSGID: LEN=8、WRITE bit16、RESP_REQ bit8，合起来0x10108
STATUS: 0表示busy；IRQ完成位为1<<tcs_id
```

这里14/30等均为十六进制offset；stride0x14=20字节。TCS配置按DT列表顺序分配：`<2,3>,<0,2>,<1,2>,<3,0>,<4,1>`，因此ACTIVE TCS0–2、SLEEP3–4、WAKE5–6、FAST7；不是把类型编号当TCS编号。[RSC:1138-1177]

可复用现有`rpmh_write`的TCS0方式，但**必须与所有HakiOS RSC写者共用`hakios_rsc_lock`，核对物理base均已切到thor配置，且TCS0 idle**。不能只改触控一处base，然后假定其他client仍对正确RSC访问。公共IRQ寄存器必须保留其他TCS位；不要触碰sleep/wake/fast-path slots或重写整个RSC配置。

当前helper每次最多3项，两个LDO分两组发送并按供电顺序等待。不生成cmd-db资源地址常量；`ldoc2/ldoc9`需动态查到合法VRM地址。

## 9. 给实现者的最小工作项/验收

建议新建ST-specific前端，而不是让现有Goodix/FocalTech协议自动猜同一设备：

1. thor-only选择，禁用另一触控线程争用；`touchscreen=1`等boot-arg可继续用，但增加明确的thor/ST选择。
2. 提取已有FIFO、GPIO、RPMh辅助；替换SE/clock/RSC/pins/AVDD策略。SPI4 read用单帧cmd+dummy+payload，完善CS保持10µs。
3. 日志分阶段：rail TCS完成 → clock vote/CBCR → GENI protocol/FIFO → GPIO reset/IRQ → raw ID → READY/FW → sense-on → raw8-byte event → normalized post。
4. 先不下载任何FW。若ID/READY失败，按variant检查SPI4 fallback与FW状态，保留错误现场；不把通信失败变成强制刷Flash。
5. 第一个有效触摸：输出raw8 bytes、ID、type、原始XY与归一化XY；验证单指DOWN→MOVE→UP，然后多指、边缘、长按，确认empty FIFO不会释放仍按住的手指。
6. 断言/边界：`id<10`、remaining≤31、RX完整、FIFO循环和TCS等待有timeout；不因SPI短读构造事件。reset/error时释放所有slot。
7. 运行前仍需确认：当前GENI固件确为SPI/FIFO可用、寄存器权限、资源共享和真实芯片variant。若不是，不把本规格的静态常量当成权限/上电已成功的证明。

**尚未验证/未完成：** thor Android T精确驱动差异；实际芯片ID；真实L1 normal/THP blob的大小/SHA及当前Flash内容；bitbang线序；当前GENI firmware的命令兼容性；3.3/1.8V与GPIO波形实测；坐标方向/精确范围实机验收。本次没有操作设备、构建/修改内核或刷写触控固件，仅写analysis材料。
