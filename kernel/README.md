# 内核与 loader 的改动

`0001-*.patch` 是对 HakiOS 内核仓库的一个提交，基于上游
[oosexgang/hakios-xnu-kernel](https://github.com/oosexgang/hakios-xnu-kernel) 的 `96ffbc532e970f3540885755d457e401e04d4707`。

```sh
git clone https://github.com/oosexgang/hakios-xnu-kernel
cd hakios-xnu-kernel
git checkout -b thor-port 96ffbc532e970f3540885755d457e401e04d4707
git am /path/to/hakios-thor/kernel/0001-*.patch
git clone https://github.com/Yu-DaTouX/hakios-thor devices/thor
make thor_defconfig && make kernel
```

内容：

- `xnuloader/loader.c`：thor 平台（Silicium UEFI 下）；首次 USB DMA 前清除 apps SMMU 中多余的 SID 0 匹配（`thor_smmu_fix_usb`）；
  内核返回后重启 USB（`thor_usb_restart`）；`oem log` 保留上一次运行的内核日志；UFS 只读诊断。
- `drivers/power/hakios.cpufreq.c`：EPSS / RSC 地址可由 `soc_epss=` / `soc_rsc=` 指定（默认仍是 POCO X5 Pro 的）。
- `xnu/files/osfmk/arm64/gic_v3_irq.c`、`loader_return.c`、`drivers/storage/hakios.ufs*`：thor 启动所需的调整。
- `tools/test-*.py`、`tools/loader*_test*`：离线回归测试。

许可：`xnu/` 与 `drivers/` 下的改动按 HakiOS 的约定属于 Apple XNU 的衍生作品，适用 APSL 2.0；`xnuloader/` 和 `tools/` 为 MIT。
