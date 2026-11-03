##
#  Copyright (c) 2011 - 2022, ARM Limited. All rights reserved.
#  Copyright (c) 2014, Linaro Limited. All rights reserved.
#  Copyright (c) 2015 - 2020, Intel Corporation. All rights reserved.
#  Copyright (c) 2018, Bingxing Wang. All rights reserved.
#  Copyright (c) Microsoft Corporation.
#
#  SPDX-License-Identifier: BSD-2-Clause-Patent
##

################################################################################
#
# Defines Section - statements that will be processed to create a Makefile.
#
################################################################################
[Defines]
  PLATFORM_NAME                  = thor
  PLATFORM_GUID                  = 7A3C1E52-5B0D-4F7E-9C51-3B8E2D7A1F42
  PLATFORM_VERSION               = 0.1
  DSC_SPECIFICATION              = 0x00010005
  OUTPUT_DIRECTORY               = Build/thorPkg
  SUPPORTED_ARCHITECTURES        = AARCH64
  BUILD_TARGETS                  = RELEASE|DEBUG
  SKUID_IDENTIFIER               = DEFAULT
  FLASH_DEFINITION               = thorPkg/thor.fdf
  USE_CUSTOM_DISPLAY_DRIVER      = 0

  #
  # 0 = SM8475
  # 1 = SM8475    (Overclocked)
  # 2 = SM7475-AB
  #
  SOC_TYPE                       = 0

!include PalimaPkg/PalimaPkg.dsc.inc

[PcdsFixedAtBuild]
  #
  # DDR Memory
  #
  gArmTokenSpaceGuid.PcdSystemMemoryBase|0x80000000

  #
  # UEFI Stack
  #
  gArmPlatformTokenSpaceGuid.PcdCPUCoresStackBase|0xAA50D000
  gArmPlatformTokenSpaceGuid.PcdCPUCorePrimaryStackSize|0x40000

  #
  # SMBIOS
  #
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemManufacturer|"Xiaomi"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemModel|"12S Ultra"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemRetailModel|"thor"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemRetailSku|"12S_Ultra_thor"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemBoardModel|"12S Ultra"

  #
  # Simple Frame Buffer
  #
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferWidth|1440
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferHeight|3200
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferColorDepth|32

  #
  # Platform PEI
  #
  gQcomPkgTokenSpaceGuid.PcdPlatformType|"LA"

  #
  # Timer: CNTFRQ_EL0 reads 0 after ABL on thor; DT arm,armv8-timer clock-frequency = 0x124f800
  #
  gSiliciumPkgTokenSpaceGuid.PcdTimerFreqOverwrite|19200000

[LibraryClasses]
  #
  # Memory Libraries
  #
  MemoryMapLib|thorPkg/Library/MemoryMapLib/MemoryMapLib.inf

  #
  # QCOM Libraries
  #
  ConfigurationMapLib|thorPkg/Library/ConfigurationMapLib/ConfigurationMapLib.inf

  #
  # thor: SEC without the SMMU detach of the display streams
  #
  PlatformSecLib|thorPkg/Library/PlatformSecLib/PlatformSecLib.inf

[Components]
  #
  # ACPI Tables
  #
  pong/AcpiTables.inf

  #
  # thor: power the USB2 path (eUSB2 repeater) before the Qualcomm USB drivers
  #
  thorPkg/Drivers/ThorUsbPowerDxe/ThorUsbPowerDxe.inf

[BuildOptions]
  # HakiOS: payload in the top 64 MiB of ABL Kernel region; never write the phone storage
  *_*_AARCH64_CC_FLAGS = -march=armv9-a+crypto+rcpc -DXNU_PAYLOAD_BASE=0xB4000000ULL -DXNU_NO_PARTITION_WRITES -DTHOR_SKIP_FVLIST -DTHOR_RESET_AT_LOAD=999 -DTHOR_SPMI_FAULT_SKIP -DTHOR_IRQ_SAMPLER -DTHOR_ARM_WDT=60000
