# Task: why does the first USB HandleEvent call never return on thor (Xiaomi 12S Ultra, SM8475)?

Static reverse engineering only. Do NOT build, flash, run devices, or modify any file outside
`E:/IOS/thor-uefi-full/analysis/`. Write the report to `E:/IOS/thor-uefi-full/analysis/usb-handleevent.md`
(Simplified Chinese), plus any helper scripts/disassembly dumps you create in the same folder.

## Situation (measured on the device)

Our UEFI (Mu-Silicium with thor's own Qualcomm DXE binaries) boots, BDS starts our loader, which:

1. signals the event group `QCOM_USB_INIT_EVENT_GUID {1c0cffce-fc8d-4e44-8c78-9c9e5b530d36}`,
2. `LocateProtocol(QCOM_USB_DEVICE_GUID {d9d9ce48-44b8-4f49-8e3e-2a3b927dc6c1})`,
3. calls `StartEx(descriptor set)` -> success, allocates two transfer buffers -> success,
4. then loops calling `HandleEvent(&msg, &size, &data)`.

Protocol layout (as our loader uses it; offsets in bytes):
`+0x00 UINT64 Revision, +0x08 Start, +0x10 Send, +0x18 HandleEvent, +0x20 AllocateTransferBuffer,
+0x28 FreeTransferBuffer, +0x30 Stop, +0x38 AbortXfer, +0x40 SetEndpointStallState, +0x48 StartEx`.

After StartEx, the DWC3 registers read: DCTL(0x0A60C704)=0x00F00000 (RUN_STOP=0, no D+ pull-up),
DSTS(0xC70C)=0x00D27D1C-ish (DEVCTRLHLT=1, COREIDLE=1), GSTS(0xC118)=0x7E800000, GEVNTCOUNT(0xC40C)=0,
GCTL(0xC110)=0x00102001 (device mode).

The very FIRST HandleEvent call never returns. From that instant our timer-interrupt PC sampler gets no more
samples (no IRQ is taken any more), and about 10 s later the whole SoC resets. So inside HandleEvent the CPU either
(a) hangs on a bus access that never completes (unclocked / powered-down / firewalled register block), or
(b) spins with interrupts masked (RaiseTPL(TPL_HIGH_LEVEL) or DAIF.I set) waiting for a bit that never comes.

Registers that we READ successfully right before the first HandleEvent (so these blocks are NOT the hang):
0x0A6F8800=0x101C0006, 0x0A6F8810=0x10000000 (DWC3 QSCRATCH), eUSB2 PHY 0x088E3000=0, 0x088E3004=0,
0x088E3008=0x01010101, EUD enable 0x088E2000=0, USB3/DP QMP PHY 0x088E8000=0x01010101, 0x088E9C14=0x86868686,
0x088E9C00=0, EUD detect 0x0C276000=1, QUP0 SE5 (I2C) 0x00994000 regs readable.

Earlier DEBUG log lines of UsbConfigDxe at its own init: "ConnectSts : Attach, Data Role : UFP (DEVICE Mode),
Lane : CC2, CoreNum : 0", "usb_repeater_init ...", "usb_shared_i2c_write, write failed reg|data: : 393280"; when the
loader starts USB: "usb_shared_repeater_reset: 0" (twice) and "usb_phy_init_success lane: 1".
Also on this boot path: PmicDxe's SPMI writes to SPMI bus 1 (APID >= 0x200) take a synchronous external abort,
which our exception handler skips (loads read as 0, except a channel STATUS register reads 1; stores dropped).

## Inputs (thor's original Qualcomm binaries; PE32+ AArch64; for these files file offset == RVA in .text)

Under `\\wsl.localhost\Ubuntu-24.04\home\thorbuild\hk\Mu-Silicium\Binaries\thor\QcomPkg\Drivers\`:
- `UsbDeviceDxe\UsbDeviceDxe.efi`  (provides QCOM_USB_DEVICE protocol: start here)
- `UsbfnDwc3Dxe\UsbfnDwc3Dxe.efi` (EFI_USBFN_IO protocol, DWC3 driver)
- `UsbConfigDxe\UsbConfigDxe.patched.efi` (despite the name: thor's unpatched original; QCOM USB config protocol,
  PHY/repeater/redriver, VBUS/cable state)
- `UsbPwrCtrlDxe\UsbPwrCtrlDxe.efi`, `PmicGlinkDxe\PmicGlinkDxe.efi` (Type-C/VBUS via ADSP) if reached
Existing helpful material in `E:/IOS/thor-uefi-full/analysis/`: `usb-repeater-static-findings.md`,
`usb-repeater-evidence.txt`, `thor-stock.dts` (Android device tree of this phone), earlier disassemblies.

## Tools

- Disassembler: in WSL, `/usr/lib/llvm-18/bin/llvm-objdump -d --no-show-raw-insn FILE` (PE images load at
  ImageBase 0, so addresses printed are RVAs). Run WSL commands from a script file, e.g. write
  `E:/IOS/thor-uefi-full/analysis/x.sh` and run
  `MSYS_NO_PATHCONV=1 wsl -d Ubuntu-24.04 -u thorbuild -- bash /mnt/e/IOS/thor-uefi-full/analysis/x.sh`
  (the Windows Git Bash shell expands `$VARS` in inline commands, so always use a script file).
- Python 3 on Windows (`python`) for parsing PE / searching bytes. Paths: use `E:/...` or the `\\wsl.localhost\...` UNC path.

## What to deliver

1. Find HandleEvent in UsbDeviceDxe: locate the protocol instance (search .data for a table whose +0x18 etc. point
   into .text, cross-referenced by the InstallProtocolInterface call with the GUID above). Give its RVA.
2. Trace what the FIRST HandleEvent call does after a successful StartEx (state machine: connect/attach handling,
   calls into UsbfnIo->EventHandler / StartController / Connect / GetVbusState, UsbConfig protocol functions,
   PmicGlink/UsbPwrCtrl, I2C repeater writes, clock/power votes). Give the call chain with RVAs.
3. List EVERY candidate for the hang on that path:
   - polling loops without a timeout (which address/bit they wait for), especially inside RaiseTPL(TPL_HIGH_LEVEL)
     (gBS->RaiseTPL is BootServices+0x18) or with interrupts masked (msr daifset);
   - MMIO accesses to blocks other than the ones already proven readable above (GCC 0x00100000.., TCSR,
     AOSS 0x0C2xxxxx, IPCC, QUP, PMIC/SPMI, GDSC, USB GDSC power-on, PHY resets).
   Rank them by likelihood in our situation (stock UEFI ran these fine before ABL; we run after ABL booted "Linux",
   i.e. after ABL's ExitBootServices de-initialised USB, and under the Gunyah hypervisor with HLOS permissions).
4. Propose the minimal on-device experiment(s) to confirm the top candidate(s) (e.g. a register our loader can read
   or write before calling HandleEvent; a byte patch adding a timeout; skipping a step), with old/new bytes and file
   offsets if you propose patches (do not create patched EFI files).

Be concrete; quote disassembly (RVA + instructions) as evidence. Reply in Simplified Chinese with a short summary.
