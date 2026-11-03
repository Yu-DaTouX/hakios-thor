# thor SECURITY_CORE / InitLock static findings

Analysis only; no device access, compilation, or source changes. All extracted bytes and disassembly remain in analysis/; do not upload vendor material.

## Image mapping

uefi_a.img SHA256 b79fcd3bbeb6c3e761af314d177a6d416cede52155ae6fd17ceca3138f112bff
001.te SHA256 17044b52d00ea90837058d96fc463b87aa302ca72ac5c1380b49b1d1ca9a9956
TE embedded uniquely at raw image offset 0x2f38. TE StrippedSize=0xf60, header size=0x28; section TE offset = PointerToRawData - 0xf60 + 0x28.
ImageBase=0xa7001000. .text RVA=0x1000, runtime VA=0xa7002000, embedded image offset=0x3000. .data runtime VA=0xa703c000, image offset=0x3d000.
For these sections raw image offset = runtime VA - 0xa7000000 + 0x1000. Raw image 0x3c920 is NOT the interface.

EFI_KERNEL_PROTOCOL at VA 0xa703c920 = TE offset 0x3a9e8 = image offset 0x3d920.
Version=0x1000a; Lock (+0x58)=0xa703c8f8.
Lock table: InitLock=0xa702a42c; InitRecursiveLock=0xa702a528; DestroyLock=0xa702a3dc; AcquireLock=0xa702a530; ReleaseLock=0xa702a5c4.

## InitLock path

0xa702a42c sets w2=0; common implementation starts 0xa702a434. Packs <=8-byte name into uint64.
0xa702a4b4 calls named-mutex lookup/create 0xa7005b18.
0xa702a4c0/c4 allocates 0x20-byte wrapper via 0xa700bde8; 0xa702a4d8 zeroes it. Wrapper signature Lock; mutex pointer at +8; named flag at +4. No thread/timer creation on this direct path.
0xa7005b18 locks global named-mutex registry at 0xa703e498 using 0xa70078a0(timeout=-1), scans packed IDs at 0xa703de80 and mutex pointers at 0xa703e188 (32 slots). New mutex allocation is 0x38 bytes via 0xa700bde8; initialized by 0xa7007720. Releases registry via 0xa70079d0.
0xa70078a0 acquires scheduler spinlock 0xa70424b0 via 0xa7002138 (SEVL/WFE/LDAXR/STXR). Reads TPIDR_EL1 at 0xa70078ec, records mutex owner at +8; increments thread byte +0x328 at 0xa7007918..20. Unlock 0xa7007a10..2c verifies owner and decrements same byte. Mismatched owner deadloops at 0xa7007a68.
On contention 0xa70079a8 calls 0xa7009020 (wait queue): current thread state becomes BLOCKED at 0xa7009094 and calls synchronous scheduler 0xa7007dc8 at 0xa7009128 for infinite timeout. Scheduling works with IRQ masked; DAIF masking is a requirement checked at 0xa7009050..54, not a barrier to this path.
Unlock with waiters calls 0xa7009440 at 0xa7007ab4, w1=1, w2=0. It can enqueue thread(s), call 0xa700b438 at 0xa7009570, then synchronous scheduler at 0xa7009574. Notification path 0xa700b438 -> 0xa70035d0 -> 0xa70067d0 -> ICC_SGI1R_EL1 write 0xa7006864, if eligible online target mask nonzero. This is not unconditional CPU_ON.
Scheduler writes TPIDR_EL1 only when selecting a different thread (0xa7007fd0 in this path); no TPIDR write on uncontended InitLock fast path. Source-level save/restore alone cannot repair stale thread objects or undo a context switch.

## Allocator origin

0xa700bde8 -> miniheap 0xa700d870. miniheap state=0xa70427f8; mutex at +0x20=0xa7042818; free-list sentinel at +0x58=0xa7042850. Existing blocks may reference dynamic memory; runtime values are not available in the disk image.
Growth at 0xa700d970 -> 0xa700bf28 -> 0xa700baf0 -> page pool 0xa7042780.
Scheduler initialization 0xa7024800/08 looks up "Sched Heap" at 0xa7038ce1, passes returned base/length at 0xa7024834 to 0xa70055a8. That saves base to 0xa703e508 and length to 0xa703e288 at 0xa7005600..04. 0xa700b9c0 uses them to initialize the page pool via 0xa700b910. Thus expected source is stock Sched Heap (cfg: 0xa76d9000/0x400000), NOT a direct gBS AllocatePool / DXE Heap 0xf8000000 call.
Current thor's Stock UEFI 2 range [0xa7602000,0xa8000000) maps and reserves that heap, as well as stock SEC Heap and stack. Need actual live free-list/current-thread pointer values before attributing failure to unmapped 0xf8000000.

## Additional FV List ABI issue

Original core function near 0xa7024e64 allocates 0x210 bytes at 0xa7024e90/94, zeros leading UINT32 at 0xa7024eb4, formats FVLCK%d, calls InitRecursiveLock at 0xa7024ed4, stores handles starting +0x18 at 0xa7024ee8 and advances byte offset by 0x40 at 0xa7024eec (8 entries). Silicium's 0x48 stride / 0x4a size and nonrecursive InitLock are not the stock layout. Byte-arithmetic fix removes one proven OOB but is not full ABI validation. This does not by itself establish the pre-decompression failure, since consumer execution has not been demonstrated there.

## Register evidence and next test

Reported before/after DAIF=0x3c0 masks D,A,I,F on current core. CNTV_CTL=5 means ENABLE=1, IMASK=0, ISTATUS=1. Pending virtual timer cannot cause current-core IRQ while I remains masked, but snapshots do not describe peers or every intermediate instruction.
First test: activate current source's THOR_SKIP_FVLIST branch, keep scheduler HOB and FD Reserved fix; omit CreateFvList and FV List HOB (not a zero/invalid substitute). Current source already contains this branch; one diagnostic edit #ifdef THOR_SKIP_FVLIST -> #if 1 enables it without any DSC changes.
Rank: (a) first; (b) conditional second, only addresses unproven external pointers and not normal InitLock heap; (d) low-priority current-core timer hygiene, not stopping other cores; (c) simple save/restore last as fix because no normal-path clobber, though logging TPIDR/current-thread state is high-value diagnostics.
No static proof yet of live contention, changed TPIDR, secondary execution, exact poisoned address, or delayed freeze cause. Returning after stock calls argues against an always-invalid pointer on the executed path.
