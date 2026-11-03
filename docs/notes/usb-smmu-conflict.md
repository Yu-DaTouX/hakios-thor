# thor USB: the first-HandleEvent hang was an SMMU stream match conflict (2026-11-03)

## Result

- With the fix below the loader enumerates on the PC (`USB\VID_18D1&PID_D00D\XNULOADER`, `fastboot getvar product` =
  `xnuloader`), `xl-thor.sh ramdisk system.apfs` moves 2361 MB in 96 s, and `XL_CMDLINE="-v rd=md0" xl-thor.sh run 60`
  boots XNU into userland: the camera shows `com.apple.xpc.launchd[1]` spawning services through xpcproxy and
  `lsd[32]` running (images: `E:/IOS/thor-run/cam/run1/`, `r60bot.png`, `r64top.png`).
- After `oem run` the loader's USB does not answer while the kernel runs: on thor the kernel runs on core 0
  itself (no "will run on core" line; `cpus=1`), so UEFI is frozen for the run by design. Until v36 it also stayed
  dead after the return; since v37 the loader restarts USB after the return (`thor_usb_restart`).
- v38 (2026-11-03 22:57) closes the loop: `xl-thor.sh enter` -> `ramdisk system.apfs` (2361 MB, 92 s) ->
  `XL_CMDLINE="-v rd=md0" xl-thor.sh run 60` -> `result: returned 242359 0`, full log `E:/IOS/thor-run/logs/225724-run.log`
  (247 KB): init (PID 1 as `/redwood/sbin/init`) 36 checks 0 failed -> `/redwood/etc/rc`: `exec /sbin/launchd.darwin`
  (libignition "hello from launchd.darwin.1", Darwin Bootstrapper 7.0.0) -> `ps -A`: PID 1 `/sbin/launchd.darwin`,
  SpringBoard, backboardd, logd, notifyd, cfprefsd, containermanagerd, wifid ...; svc_test 0 failed, surf_test 80
  checks 0 failed; MobileGestalt says iPhone10,3 / iPhone OS. Noise: `lsd[32] denied attempt to escape CPU monitor`.
- Home screen (2026-11-03 23:04, v38): `XL_CMDLINE="rd=md0 bootcpu=7 cpufreq=1" xl-thor.sh run 180` (no `-v`, so the
  kernel console does not paint over the UI; kernel on the big core 0x700, the loader keeps serving USB from core 0
  the whole run). Apple logo at ~9 s, the iOS 16 home screen (widgets, apps, dock, status bar clock) from ~30 s
  until the return at 180 s; 8 swaps of 1125x2436 to the 1440x3200 panel. Camera: `E:/IOS/thor-run/cam/run4/`,
  `home-screen.jpg`; log `E:/IOS/thor-run/logs/230347-run.log` (1.44 MB). Touch not enabled (`touchscreen=1` untried).
- Log fix in v38: `oem log` after a run composes with the last kernel log (`last_klog`); on thor only the last
  3000 bytes are echoed to the panel, so the loader's 32 KB log keeps the post-run lines.

## How it was found

Live probes (loader `thor_probes_usb`, build with `-DTHOR_PROBES_USB`): each probe swaps one instruction of a
loaded driver for a branch to a trampoline in the loader that paints a block at the bottom of the panel (hit
count in binary below it) and, for the MMIO accessors of UsbfnDwc3Dxe (RVA 0xbff8 read `[x0]`, 0xc038 write
`[x8]=w1`), the last address as a 32-bit strip; `E:/IOS/thor-run/probe-decode.py` reads them back from the camera.

Chain of the first `HandleEvent` (UsbDeviceDxe 0x1728) in UsbfnDwc3Dxe: EventHandler 0x2e78 -> 0x63c0 ->
UsbConfig+0x30 -> connect 0x61e0(dev,1) -> ChargerPort loop 0x6274 (returns) -> QSCRATCH 0xe99c -> core init
0x3868 (all DEPCMDs fine) -> 0x6b64 -> callback 0x6f44 (queue the EP0 SETUP) -> 0x9da8 -> 0x925c writes
DEPCMD0 (0x0A60C80C = 0x406, StartTransfer) -> the SoC stops (no IRQ on any core, reset ~10 s later).

At that point: TRB 0xB2038000 = {0xB217E000, 0, 8, 0x823}, event buffer 0xB2039000 (GEVNTSIZ 0x80001000), DAIF 0x300.
The memory is plain HLOS RAM (no reserved-memory node covers 0xB2xxxxxx).

Apps SMMU (0x15000000) as read by the loader before the first HandleEvent:

```
sCR0 0x220406 (SMCFCFG=1, USFCFG=1, GFIE, GFRE)  IDR0 0x4c017e71 (113 SMRs)  IDR1 0x6000004b (4K pages, 128, 75 CBs)
UsbConfigDxe HAL IOMMU: ok=1 (0x17e38/0x17e39), table 0xb2a7e0d0, domain 0xb25b9698
SMR4 0x80000000 -> S2CR 0x4 -> CB4: CBAR 0x1f000, SCTLR 0xe0 (M=0), TCR 0, TTBR0 0, FSR 0x400
SMR8 0x80000000 -> S2CR 0x8 -> CB8: same
```

Two valid SMRs match SID 0 (USB, `iommus = <&apps_smmu 0x0 0x0>`): one left from ABL's session, one from
UsbConfigDxe's attach (`domain,"USB0",0x03000000`). With SMCFCFG=1 the DWC3's first DMA (TRB fetch) is a stream
match conflict, a global fault that the EL2/EL3 side does not survive.

## Fix (loader, `thor_smmu_fix_usb`)

Before the first HandleEvent, clear SMR.VALID on every SID-0 match but the last one (here SMR4). Verified on the
device: first try enumerates. (A UEFI-side variant would clear stale SID-0 SMRs in ThorUsbPowerDxe, before
UsbConfigDxe attaches; not tried.)

## Builds

- `thor-silicium-usb-v34`: probes + fix (the run above). `v35`: fix, probes off. `v36`: v35 + screen report of
  DWC3/PHY/SMMU/GIC/repeater after a kernel run, and the fix re-applied there.
- `v37`: v36 + `thor_usb_snapshot` (DWC3 event registers, Usbfn ctx+180/181, queue, free nodes, event buffer
  cursor; GPT report `usb-after-run-gpt.md` section 7) printed before the jump and after the return, then
  `thor_usb_restart` (abort both bulk endpoints, StartEx again with the same descriptors, SMR check) so the host
  can enumerate the loader anew and fetch the run's log.
- `xl-thor.sh`: the loader's USB serial is `xnuloader`, not the phone's (fixed); `run` now logs every poll to
  `logs/<time>-run.log.poll`.
- GPT (`usb-after-run-gpt.md`): event consumption is synchronous (HandleEvent 0x1728 -> 0x2e78 -> 0x63c0 ->
  0x4ed0 -> 0xa3d4/0xa4cc), no timer or interrupt; it only runs with ctx+180 set, connected and DCTL.RUN_STOP=1.
  Masking IRQs on core 0 after NOTE_SECONDS is therefore not by itself the cause.
