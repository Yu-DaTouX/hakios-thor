# 待办与认领

想参与的话，开 issue 说明你要做哪一块，以及你手上有没有 12S Ultra。所有上机实验都只用内存启动，不刷写分区。

## GPU：Adreno 730（优先）

现状：thor 上没有 GPU 驱动，CoreAnimation 全靠 CPU 软件渲染，这是剩下卡顿的主要来源。

已知信息：

- 设备树：`qcom,adreno-gpu-gen7-4-0`，`qcom,gpu-model = "Adreno730v3"`，`qcom,chipid = <0x7030002>`。
- HakiOS 现有的 `drivers/gpu/hakios.adreno.c` 是为 POCO X5 Pro 的 Adreno 642L（a6xx）写的，按步骤点亮（`adreno=N`），
  地址都是那台手机的，**不能在 thor 上直接打开**。
- 可复用：用户态 Mesa 25.0.7（freedreno；是否已支持 a7xx 需验证）、CoreAnimation 走 OpenGL ES 的路径、内核的 `HakiosGPU` 用户接口。
- 需要移植：SM8450 的 GPU 时钟控制器和 GDSC、gen7 GMU 启动与 HFI、SQE 固件、经 TrustZone 加载 zap 着色器、GPU SMMU。
  参考 Linux `drivers/gpu/drm/msm/adreno/`（已支持 A730）和 `gpucc-sm8450.c`。
- 固件需从你自己手机的 Android 中只读获取（GMU、SQE、zap）。
- 风险：访问 Qualcomm 虚拟机管理层不允许的寄存器会让整机直接重启，必须先只读、一步一步来。

## Wi‑Fi：QCA6490（PCIe）

现状：没有驱动。`wifid` 在运行，但没有硬件。

已知信息：

- 设备树：`qcom,cnss-qca6490@b0000000`，PCIe RC 0，MHI，`wlan-en-gpio` GPIO80，五路供电（aon/dig/io/rfa1/rfa2）。
- thor 的 UEFI 没有初始化 PCIe（只有 USB 用的 `XhciPciEmulationDxe`），内核里也没有 PCIe 支持。
- 需要从零写：PCIe 控制器和 QMP PHY 初始化、MHI（状态机、BHI/BHIe 固件下载）、QMI（wlfw）跑在 MHI 上。之后数据通路和
  Apple80211 一层可以参考 HakiOS 的 WCN6750 驱动（`drivers/wifi/`，那台手机的 Wi‑Fi 走 SoC 内的 WPSS，传输方式不同）。
- 固件（amss、m3、board 数据）需从你自己的手机只读获取。

## 其他

| 任务 | 说明 |
|---|---|
| 存储（UFS） | 系统目前跑在内存盘里；loader 里只有只读诊断，详见 `docs/history/BRINGUP.md` |
| 按键 | 音量/电源键未移植 |
| 电池与充电 | loader 运行时手机不充电，长时间测试要注意电量 |
| 显示 | 帧拷贝与 TE 对齐；120 Hz |
| 清理 | loader 和 UEFI 里还留着诊断代码（`THOR_RESET_AT_LOAD`、`THOR_IRQ_SAMPLER` 等），脚本里有原作者机器的路径 |
