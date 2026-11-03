/**
  Copyright (c) 2011-2012, ARM Limited. All rights reserved.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Library/IoLib.h>
#include <Library/PlatformSecLib.h>
#include <Library/ConfigurationMapHelperLib.h>

#include "PlatformRegisters.h"

VOID
WakeUpCores ()
{
  EFI_STATUS Status;
  UINT32     EarlyInitCoreCnt;

  // Get Early Cores Count
  Status = LocateConfigurationEntry32 ("EarlyInitCoreCnt", &EarlyInitCoreCnt);
  if (EFI_ERROR (Status)) {
    return;
  }

  // Update GIC Wakers
  for (UINTN i = 0; i < EarlyInitCoreCnt; i++) {
    MmioAnd32 (GICR_WAKER_CPU (i), ~GIC_WAKER_PROCESSORSLEEP);
  }
}

VOID
PlatformInitialize ()
{
  // Wake Up Cores
  WakeUpCores ();

  // thor: no ArmSmmuDetach. The context banks are shared (UFS is on CB0) and ABL left the splash
  // framebuffer path working; reprogramming them from SEC is not needed with SimpleFbDxe.
}
