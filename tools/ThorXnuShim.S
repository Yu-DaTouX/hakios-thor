// SPDX-License-Identifier: BSD-2-Clause-Patent
// thor (Xiaomi 12S Ultra) boot shim for Silicium + HakiOS: the ARM64 Image header this phone's ABL was shown to
// accept (text_offset 0, flags 0xA), then: copy the UEFI FD to FD_BASE and an optional "XNUP" payload that follows
// it to PAYLOAD_BASE, refusing (PSCI SYSTEM_RESET: back to Android) any copy whose destination overlaps the image.
// The image size at offset 16 is patched by the packer (mkxnuimg-thor.py).
#ifndef FD_BASE
#error FD_BASE
#endif
#define PAYLOAD_LIMIT 0x03F00000          /* 64 MiB region, the last MiB is the loader's panic log */
.text

_Head:
  adr   x1, _Payload
  b     _Start
  .quad 0                                  /* text_offset */
  .quad 0                                  /* image size: patched */
  .quad 0xA                                /* flags as the stock kernel */
  .quad 0
  .quad 0
  .quad 0
  .ascii "ARM\x64"
  .long 0
_Start:
  msr   daifset, #0xf
  mrs   x9, CurrentEL
  cmp   x9, #4
  b.eq  1f
  cmp   x9, #8
  b.ne  _Abort
  mrs   x9, sctlr_el2
  b     2f
1:mrs   x9, sctlr_el1
2:tbnz  x9, #0, _Abort                     /* MMU must be off */
  tbnz  x9, #2, _Abort                     /* D-cache must be off */

  // x10 = image start, x11 = image end (FD + payload, if any)
  adr   x10, _Head
  mov   x4, x1                             /* FD source */
  ldr   x6, =FD_SIZE
  add   x11, x4, x6                        /* end of FD source = payload source */
  mov   x12, xzr                           /* payload bytes to copy (0: none) */
  ldr   w2, [x11]
  movz  w3, #0x4E58
  movk  w3, #0x5055, lsl #16
  cmp   w2, w3
  b.ne  3f
  ldr   w12, [x11, #4]                     /* payload size (after its 8-byte header) */
  add   x12, x12, #23
  and   x12, x12, #~15
  ldr   x9, =PAYLOAD_LIMIT
  cmp   x12, x9
  b.hi  _Abort
3:add   x13, x11, x12                      /* image end */

  // FD destination [FD_BASE, FD_BASE+FD_SIZE) must not overlap [x10, x13) unless it is in place
  ldr   x5, =FD_BASE
  cmp   x4, x5
  b.eq  4f
  add   x9, x5, x6
  cmp   x9, x10                            /* dest end <= image start: fine */
  b.ls  4f
  cmp   x5, x13                            /* dest start >= image end: fine */
  b.hs  4f
  b     _Abort
4:
  // payload destination [PAYLOAD_BASE, +x12) must not overlap the image either
  cbz   x12, 5f
  ldr   x7, =PAYLOAD_BASE
  add   x9, x7, x12
  cmp   x9, x10
  b.ls  5f
  cmp   x7, x13
  b.hs  5f
  b     _Abort
5:
  // copy the payload first (it lies after the FD; the FD copy cannot touch it, checked above)
  cbz   x12, 7f
  mov   x8, x11
  ldr   x7, =PAYLOAD_BASE
  mov   x9, x12
6:ldp   x2, x3, [x8], #16
  stp   x2, x3, [x7], #16
  subs  x9, x9, #16
  b.ne  6b
7:
  ldr   x5, =FD_BASE
  cmp   x4, x5
  b.eq  _Entry
  mov   x9, x6
8:ldp   x2, x3, [x4], #16
  stp   x2, x3, [x5], #16
  subs  x9, x9, #16
  b.ne  8b
_Entry:
  dsb   sy
  ic    iallu
  dsb   sy
  isb
  ldr   x5, =FD_BASE
  mov   x0, xzr
  mov   x1, xzr
  mov   x2, xzr
  mov   x3, xzr
  br    x5
_Abort:
  movz  x0, #9                             /* PSCI SYSTEM_RESET */
  movk  x0, #0x8400, lsl #16
  mov   x1, xzr
  mov   x2, xzr
  mov   x3, xzr
  smc   #0
  b     .
.ltorg
.balign 16
_Payload:
