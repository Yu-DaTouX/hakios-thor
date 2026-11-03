/** @file
  thor (Xiaomi 12S Ultra): power the USB2 path before the Qualcomm USB drivers start.

  thor's USB 2.0 runs through an eUSB2 PHY and an NXP eUSB2 repeater on I2C (QUP0 SE5, address 0x4F) whose
  3 V supply (pm8350_l2 = RPMh ldob2) sits behind the PAM client /pmic/client/usb_hs1. When ABL hands over to us
  nobody holds that vote: the repeater is unpowered, NACKs its I2C set-up, and no host ever sees the device.
  UsbConfigDxe only votes it on its EUD path, so vote it here (as UsbConfigDxe does: NPA CreateSyncClientEx at
  protocol +0x10, IssueRequest at +0x28, state 2) and keep the clients for good. Runs right after PmicDxe, which
  creates the PAM resources.
**/

#include <Uefi.h>
#include <Library/DebugLib.h>
#include <Library/UefiBootServicesTableLib.h>

typedef EFI_STATUS (EFIAPI *THOR_NPA_CREATE)(CONST CHAR8 *Resource, CONST CHAR8 *Client, UINT32 Type, UINT32 Value,
                                             VOID *Data, VOID **Handle);
typedef EFI_STATUS (EFIAPI *THOR_NPA_ISSUE)(VOID *Handle, UINT64 Value);

STATIC EFI_GUID  mThorNpaGuid = { 0x79d6c870, 0x725e, 0x489e, { 0xa0, 0xa1, 0x27, 0xe7, 0xa5, 0xd0, 0xcb, 0x35 } };

STATIC
VOID
ThorVote (
  IN UINT8        *Npa,
  IN CONST CHAR8  *Resource,
  IN CONST CHAR8  *Client
  )
{
  VOID        *Handle = NULL;
  EFI_STATUS  Create, Issue;

  Create = (*(THOR_NPA_CREATE *)(Npa + 0x10))(Resource, Client, 0x40, 0, NULL, &Handle);
  Issue  = (Handle != NULL) ? (*(THOR_NPA_ISSUE *)(Npa + 0x28))(Handle, 2) : EFI_NOT_FOUND;
  DEBUG ((DEBUG_ERROR, "thor: npa %a=2 create=%r handle=%p issue=%r\n", Resource, Create, Handle, Issue));
}

EFI_STATUS
EFIAPI
ThorUsbPowerEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  UINT8       *Npa = NULL;
  EFI_STATUS  Status;

  Status = gBS->LocateProtocol (&mThorNpaGuid, NULL, (VOID **)&Npa);
  if (EFI_ERROR (Status) || (Npa == NULL)) {
    DEBUG ((DEBUG_ERROR, "thor: npa protocol not found: %r\n", Status));
    return EFI_SUCCESS;
  }

  ThorVote (Npa, "/pmic/client/usb_hs1", "thor_usb_hs1");
  ThorVote (Npa, "/pmic/client/usb_ss1", "thor_usb_ss1");
  return EFI_SUCCESS;
}
