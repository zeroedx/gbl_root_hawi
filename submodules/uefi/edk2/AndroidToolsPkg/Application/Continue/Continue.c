/** @file
 *  Continue - hand the boot back to the firmware.
 *
 *  The boot menu is a Boot#### option in front of the firmware's own boot
 *  order. Picking "Android" starts this stub, whose only job is to return
 *  EFI_WARN_STALE_DATA: the boot manager treats the option as done and moves
 *  on to the stock loader, which boots Android with its QTVM chain intact.
 *
 *  Copyright (c) 2026, contributors to the canoe ABL tree.
 *  SPDX-License-Identifier: BSD-3-Clause
 */

#include <Uefi.h>

/**
  Entry point: always asks the caller to continue with the next boot option.

  @param  ImageHandle  Image handle of this application.
  @param  SystemTable  Pointer to the system table.

  @retval EFI_WARN_STALE_DATA  Continue with the firmware boot order.
**/
EFI_STATUS
EFIAPI
ContinueEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  return EFI_WARN_STALE_DATA;
}
