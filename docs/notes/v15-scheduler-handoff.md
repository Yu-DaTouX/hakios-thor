# v15: scheduler handoff and Mu timer-context investigation

Static analysis only. No device access, builds, or source/vendor file edits.

## Evidence update

User measured CNTFRQ=0x124f800 at SEC/every driver load, TPIDR_EL1=0xa76e3718 in stock Sched Heap, and freeze mid-print after IPCC. Withdraw zero-CNTFRQ as v15 cause; do not apply previous frequency-guard bypass.

## Published MP interface, stock table 0xa703c818

+0x00 MaxCpuCount -> 0xa7009fe0 (returns 8)
+0x08 AvailCpuCount -> 0xa70057f8 (reads 0xa703dd80)
+0x10 InitDeferredCores -> 0xa7005808 (can invoke CPU_ON)
+0x18 CurrCpu -> 0xa7005af8
+0x20 IsCpuActive -> 0xa7009fe8
+0x28 ActiveMask -> 0xa700a108 (reads 0xa7042740 under stock thread lock)
+0x30 OnlineMask -> NULL in this binary: do not call blindly
+0x38 ShutdownScheduler -> 0xa7005918
+0x40 PowerOffCpu -> 0xa70058a8
+0x48 PowerOnCpu -> 0xa7005910 (RET/no-op in this binary)
+0x50 SleepCpu -> 0xa7027f10 (complex low-power path; not safe preemption-disable API)

QcomPkg/Include/Protocol/EFIKernelInterface.h:559..570 describes these. No verified published Sched->Disable/DisablePreemption function in inspected interface. ThreadSetPinnedCpu exists but pinning a thread does not stop peers or disable scheduling; reserved slots must not be guessed.

ShutdownScheduler signals per-core shutdown events from 0xa703de08 via EventSignal 0xa7007578 at 0xa700594c, skips current CPU, sets current idle bit through 0xa700a068, then BUSY-WAITS without timeout for peer active bits at 0xa7005980..5990. At 0xa70059a0 masks local IRQ; 0xa70059a8 disables CPU interrupt interface through 0xa7006200, and 0xa70059ac disables distributor through 0xa7006160. Not a harmless scheduler flag.
PowerOffCpu intersects requested mask with stock active mask, signals events, then unconditionally ThreadSleep(100) via 0xa70058fc -> 0xa7008a78. Even zero applicable peers does not eliminate that stock sleep.
Shutdown worker 0xa7005568 sleeps 10ms, waits on its per-core event, stops local CNTV at 0xa700558c -> 0xa70070c8, clears active bit at 0xa7005590 -> 0xa700a000, disables local GIC and invokes PSCI CPU_OFF 0x84000002 through 0xa7002540. This is stronger than idle WFI, but requires functioning stock scheduler/events and appropriate interrupt state to run.
The final current-CPU shutdown tail does not explicitly stop CNTV; pending CNTV_CTL=5 on the boot CPU therefore does not prove ShutdownScheduler was never called. No decoded direct BL/B calls to 0xa7005918/58a8 in the core TE. Does not exclude indirect calls from DXE/ABL/EBS handlers. Full original ExitBootServices callback closure is not supplied/established: cannot assert ABL did or did not park peers. EBS itself is not proof of physical CPU_OFF.

## Affinity probe caveat

0xa70023a0..23bc converts logical core N to MPIDR affinity N << shift; inspected platform config sets shift=8 (0xa703c394, copied through config adapter into 0xa703d308). Getter 0xa70026a0 performs inverse. Thus do not use target_cpu=0..7 blindly in PSCI AFFINITY_INFO: use real MPIDR encoding (here N<<8 according to stock config). ON includes a WFI/idle CPU, not necessarily active application execution. Compare with read-only stock private active mask at 0xa7042740; physical OFF with private active bit set signals stale scheduler state.

## Callback-context path is real; actual offending callback remains unlocated

Mu_Basecore/ArmPkg/Drivers/TimerDxe/TimerDxe.c:287..337:
IRQ -> RaiseTPL(HIGH), EOI, mTimerNotifyFunction at :310, rearm compare at :332, RestoreTPL at :337.
Core/Dxe/Event/Timer.c:188..216 CoreTimerTick updates time/signals internal timer-check event; :94..151 CoreCheckTimers signals expired events.
Core/Dxe/Event/Tpl.c:130 enables IRQ before :133 CoreDispatchEventNotifies; Event/Event.c:194 directly calls NotifyFunction. This can run callback on the timer IRQ call chain while lowering TPL, not in a separately provisioned stock scheduler thread. Not every event callback runs in that physical IRQ context (other RestoreTPL paths dispatch too).
EFIKernelInterface.h:237 forbids event waits in interrupt context; :292 says mutexes only safe from thread context. Mu callback context does not become a valid stock scheduler thread merely because TPIDR still points at the inherited thread object.
Blocking stock mutex path 0xa70078a0 -> 0xa7009020 -> 0xa7009128 calls scheduler 0xa7007dc8. ThreadSleep 0xa7008a78 also calls scheduler at 0xa7008b38. Scheduler changes TPIDR at 0xa7007fd0, then 0xa700810c -> 0xa7003090 -> 0xa7002008: saves current SP to old thread arch context at 0xa7002034, switches SP at 0xa7002038. In v15 it can save Mu callback/IRQ continuation into the inherited 0xa76e3718 object, choose another stock thread/idle loop, and strand Mu until that stock thread becomes runnable/rescheduled. Lost stock timeout/IPI handling can prevent that; this is a conditional mechanism, not proof it occurred.
Same-TPIDR callback reentry can alternatively reacquire a nonrecursive mutex owned by interrupted code and hit 0xa7007988 assertion/panic; distinct from simply lacking timeout ticks.
ULog/IPCC/GLink binaries were narrowly scanned for direct boot-service timer registration. No verified direct gBS->SetTimer path was established; do not state that all three create periodic timer callbacks. A function-table load at +0x58 alone is not proof it is gBS. Need a concrete NotifyFunction trace/PC before naming a driver.

## Bridge search result

Inspected Silicon/Qualcomm/QcomPkg, Silicon/Silicium/SiliciumPkg, Resources/MuPatches, actual ArmPkg TimerDxe and ArmGicDxe. No stock kernel tick/SGI/context bridge found. Timer.patch adds only zero-frequency fallback using PcdTimerFreqOverwrite, not a scheduler integration.
ArmGicV3Dxe.c:482..509 dispatches own registered handlers; unknown valid INTID logs Spurious GIC interrupt at :507 and EOIs at :508. It does not jump into stock dispatcher. Init :809 onwards disables sources (includes local SGI/PPI IDs as loop starts at 0) and creates its own handler table. So unknown SGI is not by itself a demonstrated deadloop; it can instead mean dropped scheduler work/wakeup.
Mu TimerDxe rearms same CNTV and invokes only its own notify hook, not stock callback at 0xa70404f8. Preserved memory and scheduler HOB alone do not provide coexistence.
Pong runtime handoff/build/vendor differences are not proven here. Shared source has no general coexistence mechanism, so pong's reported survival cannot prove thor may safely use arbitrary blocking stock APIs from Mu callback context.

## Minimal next test

Do not call ShutdownScheduler/PowerOffCpu after handoff as first test: they can themselves hang and destroy GIC state.
One-variable diagnostic: in actual ArmPkg TimerDxe TimerInterruptHandler change only `if (mTimerNotifyFunction != 0)` to `if (FALSE && (mTimerNotifyFunction != 0))`. Keep timer IRQ, EOI, compare rearm and RestoreTPL intact. This suppresses timer-driven CoreTimerTick/event notifications but keeps the hardware IRQ path active. It intentionally stops UEFI software timer time; not a shipping fix. Non-timer protocol notifications still dispatch.
If early random freeze disappears: timer-derived notification/reentry path gains support; next instrument Event.c NotifyFunction entry/exit with memory breadcrumbs (avoid recursive DEBUG from IRQ). If unchanged: examine raw IRQ/SGI, external core/shared state, stack/memory effects, not assume timer callbacks.
PSCI probe and this test answer different questions; do not fold physical OFF results into assumptions about stock run queues.
