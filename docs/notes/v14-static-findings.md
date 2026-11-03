# thor DEBUG v14 static analysis

No device access/build/source or vendor binary changes. Only analysis files created.

## Immediate blocker: ChipInfo timer constructor

Provided ChipInfoDxe.efi SHA256 a5e82f79034ac268c4dd194218153ec863d63c3a8a8dc63c35106e87497ba750. PE raw offsets equal RVAs in relevant .text.
Constructor list RVA 0x1450 BL 0x2e0c. There 0x2e14 calls 0x1ccc (MOV X0,#1; RET); 0x2e1c BL 0x52a0; 0x52a0 B 0x567c; 0x567c MRS X0,CNTFRQ_EL0; RET. Zero at 0x2e20 branches to 0x2e5c. It invokes DebugAssert(ArmArchTimerLib.c,76,"ArmGenericTimerGetTimerFreq () != 0") at 0x2e70 then unconditional self-branch 0x2e74. No division-by-zero required. Reported CNTFRQ=0 satisfies this blocker if execution reaches that constructor.
PlatformInfoDxe SHA256 3f145b99b08d51817f0df6b9cb5e17d0da427712c60fd6c2cfb924363e62d625 has same path: constructor-list BL 0x139c -> 0x1d60; 0x1d70 BL 0x4220 -> raw MRS at 0x42e0; zero at 0x1d74 -> assert call 0x1dc4 and self-branch 0x1dc8.
EnvDxe SHA256 ea68b30ccd06ed059ddbd1baf5f55f88f9e88f2bb2beb1dc95387e1b482c4024 has analogous constructor at RVA 0x6de8 but getter 0x37a4 is MOV X0,#1; RET in the supplied binary. Its raw MRS getter 0xb28c still exists. Thus Env passing does not establish nonzero CNTFRQ.
Minimal diagnostic: patch only loaded ChipInfo constructor call instruction at RVA 0x2e1c from 0x94000921 to 0xd2800020 (MOV X0,#1). Do not apply here. Keep v14 scheduler-HOB/skip-FVList/memory/timer setup unchanged. If execution reaches PlatformInfo and stops at its analogous ctor, this is the predicted result. This is a guard-bypass diagnostic, NOT a correct global 19.2MHz timer implementation. An 8-byte MRS/RET getter cannot be replaced in-place with a 12-byte MOVZ/MOVK/RET sequence without overwriting the next function. No literal 19200000 found in these two PE files.

## CPU Vectors

Env RVA 0x1e34: lookup CPU Vectors via 0x3e38, compare base 0xa7600000 at 0x1e98, mismatch asserts EnvDxe.c:756. At 0x1ea8 call 0x7060; 0x7060 sets page AP bits 0xc0 and invokes page table update path 0x700c -> 0x6e70. Failure string is RO:... [Failed]. No VBAR write / vector copy / kernel interrupt-handler installation in this routine. Only VBAR read in Env disassembly is diagnostic.
Original core SEC selects VBAR=0xa7600000 at VA 0xa700e314/18; its UEFI exception initialization copies template [0xa7023d08,0xa7024508) to configured vector address and sets VBAR at 0xa7023c20. Configured vector base comes from constant 0xa7035d28 (verify value before interpreting).
Scheduler uses separate vector table 0xa7004000, selected at 0xa7002668 and 0xa700276c. Current-EL SPx IRQ entry 0xa7004280 -> dispatcher 0xa7006a20 at 0xa70042c4; dispatcher reads ICC_IAR1 at 0xa7006a44, indexes local handlers, calls handler at 0xa7006a90, EOI at 0xa7006a94; nonzero handler result leads scheduler IRQ-exit handling 0xa7008908 from 0xa70042cc.

## IRQs/timer and secondary cores

Static platform config at 0xa703c390: words 0x10,8,8,6,0x1b; GICD=0x17100000, GICR=0x17180000, stride=0x40000.
Config adapter 0xa702474c -> 0xa70023c8 -> GIC config 0xa70067a0 stores SGI base=6 at 0xa703e550; timer INTID=27 stored at 0xa703d394. SGI6 and SGI7 handlers installed/enabled at 0xa7003610. Sending routine 0xa70035d0 adds SGI base to selector; ICC_SGI1R write at 0xa7006864.
Timer is CNTV, not CNTP. Init 0xa7007108 installs timer IRQ handler 0xa7006e08 and unmasks configured INTID at 0xa70072e8..7308. On IRQ handler disables CNTV_CTL at 0xa7006e0c, converts CNTVCT to cached time and calls callback at [0xa70404f8]. One-shot programming 0xa7007030 stores callback, writes CNTV_CVAL at 0xa7007078 then CNTV_CTL=1 at 0xa7007084. 0xa7007378 sets CNTV_TVAL=0 then enables it. These accesses conflict with Mu virtual-timer ownership if vendor calls reach stock timer/scheduler logic.
Original scheduler initialization 0xa7005180 receives MaxCoreCnt/EarlyInitCoreCnt and can invoke PSCI CPU_ON 0x84000003 via 0xa7002498 at 0xa70052cc. Secondary initialization 0xa70053c0 registers per-core handlers, enables CNTV at 0xa7005448 and arms immediate tick at 0xa700544c. Idle loop 0xa7008fc8 clears DAIF.I at 0xa7009008 and WFI-loops 0xa7009010..18. Thus EarlyInitCoreCnt=2 supports a live secondary running stock scheduler or idle, not necessarily powered off. No ABL teardown implementation supplied: cannot prove live state after ABL.

## All decoded stock-core CNTFRQ reads and frequency divisors

Only MRS CNTFRQ instructions in core .text: 0xa700711c and 0xa70323f8. There is an EL3 startup MSR at 0xa700e24c, loading 19200000 from literal 0xa700e1e0.
Scheduler init 0xa7007108 accepts explicit nonzero frequency in W1 (0xa7007318) or reads CNTFRQ at 0xa700711c. Zero branches before division at 0xa7007124 to 0xa7007320, which logs Failed to initialize timer, frequency is 0 via printf 0xa700d2f8 and RETURNS, without conversion/IRQ setup. Not an automatic divide trap or self-loop there.
Direct frequency-derived UDIVs: 0xa7007150, 0xa7007188, 0xa70071b8, 0xa70071d0; self-test helpers 0xa7006f48 and 0xa7006fec divide by the supplied Hz argument. Cached fixed-point conversion tables at 0xa70404e8..04f3 (ms), 0xa7040508..0513 (ns), 0xa7040518..0523 (time->ticks); these remain initialized independently of a later reset of CNTFRQ. Runtime use often also hardcodes the 19.2MHz conversion, e.g. CNTVCT*10/192 in thread statistics. Do not patch a single coefficient as if it were a plain Hz field.
Other raw getter 0xa70323f8 is exported internally through 0xa702cdd0; GetPerformanceCounterProperties-like wrapper 0xa701bf24 returns it. Time-to-ns converter 0xa701bf3c selects fixed-at-build constant 0xa7035d24 (already 0x0124f800=19200000), using raw getter only if that constant is zero. So this core already DOES know 19.2MHz in that library path. Another consumer 0xa70190dc checks the reported frequency and returns zero if invalid; no verified infinite wait solely from this path.
AArch64 UDIV/SDIV with zero divisor produce zero rather than a division exception; caller checks/assertions or resulting deadlines decide behavior. In ChipInfo/PlatformInfo, raw getter has only its wrapper and ctor as decoded direct callers, so the immediate issue is explicit zero assertion, not identified frequency division sites. No configuration-map lookup in those getter/ctor chains. Mu PcdTimerFreqOverwrite cannot change precompiled driver code.

## Environment dependency/ranking

1. Explicit ChipInfo CNTFRQ zero constructor loop: strongest current blocker; verify with one-word diagnostic above.
2. Stock scheduler reentry after Mu owns VBAR/GIC/CNTV: genuine architectural incompatibility, not automatically bridged by scheduler HOB. Blocking calls need TPIDR/current-thread state, stock heap/spinlock coherence, progress of peers and stock timeout/tick/SGIs. Stock timer programming can overwrite Mu deadline; Mu IRQ handler has no demonstrated bridge to stock callbacks. Exact Mu unknown-SGI behavior cannot be asserted because ArmGicDxe implementation is outside allowed sources.
3. Live secondary stock execution / lost IPI or timer progress: possible per original core code, but ABL post-handoff state unverified.
4. Missing external heap/device state: remains unproven; normal InitLock miniheap is Sched Heap already mapped, not a reason to blindly map/reclaim stock DXE heap.
No full root-cause claim for a random secondary race without live PCs/interrupt IDs. No vendor timer/GIC bridge or complete shutdown solution implemented in this analysis.
