# 屏幕每秒只刷新一次：命令模式面板的 autorefresh

## 现象

触摸位置正确，但滑动明显卡顿。把渲染像素降到 1/2.25（`fbscale=2`）后，系统自己的帧时间从中位数 35 ms 降到 16.6 ms，
主观手感却没有变化。

## 原因

thor 的屏幕是命令模式 DSC 面板（Android 命令行：`msm_drm.dsi_display0=qcom,mdss_dsi_l1_38_0c_0a_dsc_cmd`）。命令模式面板
自己保存一份画面，只有显示控制器（DPU）发送时才更新：要么每帧写 CTL_START，要么由 bootloader 开启的 autorefresh 每隔 N 个
TE（tearing）信号自动发送一次。HakiOS 的 `MiniIOMobileFramebuffer` 只往帧缓冲内存里写，不触发 CTL_START，所以屏幕的实际刷新率
完全取决于 autorefresh。

bootloader 留下的配置（`drivers/gpu/hakios.thordpu.c`，`thor_dpu=1` 只读测得）：

```
INTF_1 + 0x2b4  INTF_TEAR_AUTOREFRESH_CONFIG = 0x8000003c   开启，每 60 个 TE 刷新一次
as found: INTF_1 over 1300 ms: frame counter +1             约 1 Hz
```

## 修复

`thor_dpu_ar=1` 把它写成 `0x80000001`（每个 TE 都刷新）：

```
dpu: INTF_1 autorefresh 0x8000003c -> 0x80000001
after: INTF_1 over 1319 ms: frame counter +80               约 60 Hz
```

`thor_dpu_delay=2` 让它在驱动启动 2 秒后生效。

## 寄存器来源

Linux `drivers/gpu/drm/msm/disp/dpu1/catalog/dpu_8_1_sm8450.h`（DPU 在 `0x0ae01000`，INTF_1 偏移 `0x35000`，带 tear check）
和 `dpu_hw_intf.c`（`INTF_FRAME_COUNT 0x0ac`，`INTF_TEAR_* 0x280..0x2b4`，`AUTOREFRESH_CONFIG = BIT(31) | 每次刷新的 TE 数`）。

## 后续可做

- 帧的拷贝和 TE 不同步，偶尔会有重复帧或跳帧；可以按 `INTF_TEAR_LINE_COUNT` 对齐拷贝时机。
- 手机规格支持 120 Hz，目前 TE 是 60 Hz（实测每秒约 60 帧）。
