APRIORI DXE {
  INF MdeModulePkg/Core/Dxe/DxeMain.inf
  INF MdeModulePkg/Universal/PCD/Dxe/Pcd.inf
  INF QcomPkg/Drivers/IortDtDxe/IortDtDxe.inf

  INF Binaries/thor/QcomPkg/Drivers/EnvDxe/EnvDxe.inf

  INF MdeModulePkg/Universal/ReportStatusCodeRouter/RuntimeDxe/ReportStatusCodeRouterRuntimeDxe.inf
  INF MdeModulePkg/Universal/StatusCodeHandler/RuntimeDxe/StatusCodeHandlerRuntimeDxe.inf
  INF MdeModulePkg/Core/RuntimeDxe/RuntimeDxe.inf
  INF ArmPkg/Drivers/CpuDxe/CpuDxe.inf
  INF ArmPkg/Drivers/ArmGicDxe/ArmGicDxe.inf
  INF EmbeddedPkg/MetronomeDxe/MetronomeDxe.inf
  INF ArmPkg/Drivers/TimerDxe/TimerDxe.inf

  INF Binaries/thor/QcomPkg/Drivers/SmemDxe/SmemDxe.inf
  INF Binaries/thor/QcomPkg/Drivers/DALSYSDxe/DALSYSDxe.inf
  INF Binaries/thor/QcomPkg/Drivers/HWIODxe/HWIODxe.inf
  INF Binaries/thor/QcomPkg/Drivers/ChipInfoDxe/ChipInfoDxe.inf
  INF Binaries/thor/QcomPkg/Drivers/PlatformInfoDxe/PlatformInfoDxe.inf
  INF Binaries/thor/QcomPkg/Drivers/HALIOMMUDxe/HALIOMMUDxe.inf
  INF Binaries/thor/QcomPkg/Drivers/ULogDxe/ULogDxe.inf
  INF Binaries/thor/QcomPkg/Drivers/IPCCDxe/IPCCDxe.inf
  INF Binaries/thor/QcomPkg/Drivers/GLinkDxe/GLinkDxe.inf
  INF Binaries/thor/QcomPkg/Drivers/CmdDbDxe/CmdDbDxe.inf
  INF Binaries/thor/QcomPkg/Drivers/PwrUtilsDxe/PwrUtilsDxe.inf
  INF Binaries/thor/QcomPkg/Drivers/NpaDxe/NpaDxe.inf
  INF Binaries/thor/QcomPkg/Drivers/RpmhDxe/RpmhDxe.inf
  INF Binaries/thor/QcomPkg/Drivers/VcsDxe/VcsDxe.inf
  INF Binaries/thor/QcomPkg/Drivers/ClockDxe/ClockDxe.inf
  INF Binaries/thor/QcomPkg/Drivers/ICBDxe/ICBDxe.inf
  INF Binaries/thor/QcomPkg/Drivers/ShmBridgeDxe/ShmBridgeDxeLA.inf
  INF Binaries/thor/QcomPkg/Drivers/TzDxe/ScmDxeLA.inf
  INF Binaries/thor/QcomPkg/Drivers/TLMMDxe/TLMMDxe.inf
  INF Binaries/thor/QcomPkg/Drivers/I2CDxe/I2CDxe.inf
  INF Binaries/thor/QcomPkg/Drivers/SPMIDxe/SPMIDxe.inf

  INF MdeModulePkg/Universal/ResetSystemRuntimeDxe/ResetSystemRuntimeDxe.inf

  INF Binaries/thor/QcomPkg/Drivers/PmicDxe/PmicDxeLa.inf
  INF thorPkg/Drivers/ThorUsbPowerDxe/ThorUsbPowerDxe.inf

  INF MdeModulePkg/Universal/Disk/DiskIoDxe/DiskIoDxe.inf
  INF MdeModulePkg/Universal/Disk/PartitionDxe/PartitionDxe.inf
  INF MdeModulePkg/Universal/Disk/UnicodeCollation/EnglishDxe/EnglishDxe.inf

  INF Binaries/thor/QcomPkg/Drivers/SdccDxe/SdccDxe.inf
  # thor test: no UFSDxe  INF Binaries/thor/QcomPkg/Drivers/UFSDxe/UFSDxe.inf

  INF FatPkg/EnhancedFatDxe/Fat.inf

  INF Binaries/thor/QcomPkg/Drivers/TzDxe/TzDxeLA.inf

  INF MdeModulePkg/Universal/Variable/RuntimeDxe/VariableRuntimeDxe.inf

  INF Binaries/thor/QcomPkg/Drivers/DDRInfoDxe/DDRInfoDxe.inf
  INF Binaries/thor/QcomPkg/Drivers/FeatureEnablerDxe/FeatureEnablerDxe.inf

!if $(USE_CUSTOM_DISPLAY_DRIVER) == 1
  INF Binaries/thor/QcomPkg/Drivers/DisplayDxe/DisplayDxe.inf
!else
  INF SiliciumPkg/Drivers/SimpleFbDxe/SimpleFbDxe.inf
!endif

  INF Binaries/thor/QcomPkg/Drivers/PILProxyDxe/PILProxyDxe.inf
  # thor test: no PILDxe (needs the FvList HOB)  INF Binaries/thor/QcomPkg/Drivers/PILDxe/PILDxe.inf
  INF Binaries/thor/QcomPkg/Drivers/SPSSDxe/SPSSDxe.inf

  INF MdeModulePkg/Universal/WatchdogTimerDxe/WatchdogTimer.inf
  INF MdeModulePkg/Universal/SecurityStubDxe/SecurityStubDxe.inf
  INF EmbeddedPkg/EmbeddedMonotonicCounter/EmbeddedMonotonicCounter.inf
  INF EmbeddedPkg/RealTimeClockRuntimeDxe/RealTimeClockRuntimeDxe.inf
  INF MdeModulePkg/Universal/PrintDxe/PrintDxe.inf
  INF MdeModulePkg/Universal/DevicePathDxe/DevicePathDxe.inf
  INF MdeModulePkg/Universal/CapsuleRuntimeDxe/CapsuleRuntimeDxe.inf
  INF MdeModulePkg/Universal/HiiDatabaseDxe/HiiDatabaseDxe.inf
  INF MdeModulePkg/Universal/BdsDxe/BdsDxe.inf

  INF Binaries/thor/QcomPkg/Drivers/PmicGlinkDxe/PmicGlinkDxe.inf
  INF Binaries/thor/QcomPkg/Drivers/UsbPwrCtrlDxe/UsbPwrCtrlDxe.inf
  INF Binaries/thor/QcomPkg/Drivers/QcomChargerDxe/QcomChargerDxeLA.inf
  INF Binaries/thor/QcomPkg/Drivers/ChargerExDxe/ChargerExDxe.inf
  INF Binaries/thor/QcomPkg/Drivers/UsbfnDwc3Dxe/UsbfnDwc3Dxe.inf
  INF Binaries/thor/QcomPkg/Drivers/XhciPciEmulationDxe/XhciPciEmulationDxe.inf
  INF Binaries/thor/QcomPkg/Drivers/XhciDxe/XhciDxe.inf

  INF MdeModulePkg/Bus/Usb/UsbBusDxe/UsbBusDxe.inf
  INF MdeModulePkg/Bus/Usb/UsbKbDxe/UsbKbDxe.inf
  INF MdeModulePkg/Bus/Usb/UsbMassStorageDxe/UsbMassStorageDxe.inf

  INF Binaries/thor/QcomPkg/Drivers/UsbMsdDxe/UsbMsdDxe.inf
  INF Binaries/thor/QcomPkg/Drivers/UsbDeviceDxe/UsbDeviceDxe.inf
  INF Binaries/thor/QcomPkg/Drivers/UsbConfigDxe/UsbConfigDxe.inf
  INF Binaries/thor/QcomPkg/Drivers/UsbInitDxe/UsbInitDxe.inf
  INF Binaries/thor/QcomPkg/Drivers/ButtonsDxe/ButtonsDxe.inf
  INF Binaries/thor/QcomPkg/Drivers/TsensDxe/TsensDxe.inf
  INF Binaries/thor/QcomPkg/Drivers/LimitsDxe/LimitsDxe.inf
!if $(USE_CUSTOM_DISPLAY_DRIVER) == 1
  INF Binaries/thor/QcomPkg/Drivers/CPRDxe/CPRDxe.inf
!endif
  INF Binaries/thor/QcomPkg/Drivers/GpiDxe/GpiDxe.inf
  INF Binaries/thor/QcomPkg/Drivers/UCDxe/UCDxe.inf
  INF Binaries/thor/QcomPkg/Drivers/RNGDxe/RngDxe.inf

  INF EmbeddedPkg/SimpleTextInOutSerial/SimpleTextInOutSerial.inf
  INF MdeModulePkg/Universal/Console/ConPlatformDxe/ConPlatformDxe.inf
  INF MdeModulePkg/Universal/Console/ConSplitterDxe/ConSplitterDxe.inf
  INF MdeModulePkg/Universal/Console/GraphicsConsoleDxe/GraphicsConsoleDxe.inf

  # (not in thor firmware) INF Binaries/pong/QcomPkg/Drivers/NT_DeviceInfoDxe/NT_DeviceInfoDxe.inf
  # (not in thor firmware) INF Binaries/pong/QcomPkg/Drivers/BootloaderLoggingDxe/BootloaderLoggingDxe.inf
}
