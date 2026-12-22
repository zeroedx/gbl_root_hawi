/*
 * Copyright (c) 2009, Google Inc.
 * All rights reserved.
 *
 * Copyright (c) 2009-2021, The Linux Foundation. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 *     * Redistributions of source code must retain the above copyright
 *       notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above copyright
 *       notice, this list of conditions and the following disclaimer in the
 *       documentation and/or materials provided with the distribution.
 *     * Neither the name of The Linux Foundation nor
 *       the names of its contributors may be used to endorse or promote
 *       products derived from this software without specific prior written
 *       permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
 * NON-INFRINGEMENT ARE DISCLAIMED.  IN NO EVENT SHALL THE COPYRIGHT OWNER OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS;
 * OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
 * WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR
 * OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF
 * ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 */

/*
 *  Changes from Qualcomm Innovation Center are provided under the following license:
 *
 *  Copyright (c) 2022 - 2025 Qualcomm Innovation Center, Inc. All rights
 *  reserved.
 *
 *  Redistribution and use in source and binary forms, with or without
 *  modification, are permitted (subject to the limitations in the
 *  disclaimer below) provided that the following conditions are met:
 *
 *      * Redistributions of source code must retain the above copyright
 *        notice, this list of conditions and the following disclaimer.
 *
 *      * Redistributions in binary form must reproduce the above
 *        copyright notice, this list of conditions and the following
 *        disclaimer in the documentation and/or other materials provided
 *        with the distribution.
 *
 *      * Neither the name of Qualcomm Innovation Center, Inc. nor the names of its
 *        contributors may be used to endorse or promote products derived
 *        from this software without specific prior written permission.
 *
 *  NO EXPRESS OR IMPLIED LICENSES TO ANY PARTY'S PATENT RIGHTS ARE
 *  GRANTED BY THIS LICENSE. THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT
 *  HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED
 *  WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF
 *  MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
 *  IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR
 *  ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 *  DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE
 *  GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 *  HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 *  LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 *  OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH
 *  DAMAGE.
 */

#include "AutoGen.h"
#include "LinuxLoaderLib.h"
#include <FastbootLib/FastbootMain.h>
#include <Guid/FileInfo.h>
#include <Library/DevicePathLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PartitionTableUpdate.h>
#include <Library/PrintLib.h>
#include <Library/ShutdownServices.h>
#include <Library/StackCanary.h>
#include "Library/ThreadStack.h"
#include <Protocol/EFICardInfo.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/SimpleTextIn.h>
#include "SuperFbMenu.h"
#include <Library/SfbConfigStore.h>
#include <AndroidToolsUi.h>

#define MAX_APP_STR_LEN 64
#define MAX_NUM_FS 10
#define DEFAULT_STACK_CHK_GUARD 0xc0c0c0c0
#define BOOT_MENU_KEY_TIMEOUT_MS 2000

/* Installed for the lifetime of the boot: a second start of this image means
   the firmware came back to us, and it must then fall through instead of
   running the menu (and the resident driver) a second time. */
STATIC EFI_GUID  mSfbSessionGuardGuid = {
  0x2f6b91c4, 0x5d38, 0x4a12,
  { 0x8e, 0x47, 0x1b, 0x9a, 0x63, 0x05, 0xc8, 0x2d }
};

STATIC EFI_HANDLE  mSfbLogVolume = NULL;
STATIC BOOLEAN     mSfbLogStarted = FALSE;






















STATIC UINT8
WaitForVolumeUpKey (IN UINT32 TimeoutMs)
{
  EFI_STATUS    Status;
  EFI_EVENT     TimerEvent;
  EFI_EVENT     WaitList[2];
  UINTN         EventIndex;
  EFI_INPUT_KEY Key;
  UINT8         KeyDetected = 0;


  if (gST->ConIn == NULL || gST->ConIn->WaitForKey == NULL) {
    DEBUG ((EFI_D_ERROR, "Boot menu input is unavailable\n"));
    return FALSE;
  }
  gST->ConIn->Reset (gST->ConIn, FALSE);


  Status = gBS->CreateEvent (
                  EVT_TIMER,
                  TPL_CALLBACK,
                  NULL,
                  NULL,
                  &TimerEvent
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "CreateEvent Timer failed: %r\n", Status));
    return FALSE;
  }


  Status = gBS->SetTimer (
                  TimerEvent,
                  TimerRelative,
                  (UINT64)TimeoutMs * 10000
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "SetTimer failed: %r\n", Status));
    gBS->CloseEvent (TimerEvent);
    return FALSE;
  }


  WaitList[0] = TimerEvent;
  WaitList[1] = gST->ConIn->WaitForKey;

  while (TRUE) {
    Status = gBS->WaitForEvent (2, WaitList, &EventIndex);
    if (EFI_ERROR (Status)) {
      DEBUG ((EFI_D_ERROR, "WaitForEvent failed: %r\n", Status));
      break;
    }

    if (EventIndex == 1) {

      Status = gST->ConIn->ReadKeyStroke (gST->ConIn, &Key);
      if (!EFI_ERROR (Status)) {
        DEBUG ((EFI_D_INFO, "Key detected: ScanCode=0x%x, UnicodeChar=0x%x\n",
                Key.ScanCode, Key.UnicodeChar));

        if (Key.ScanCode == SCAN_UP) {

          KeyDetected = 1;
          break;
        }

        DEBUG ((EFI_D_INFO, "Not volume up key, continue waiting...\n"));
      }
    } else {

      DEBUG ((EFI_D_INFO, "Timeout: %d ms expired, no volume up key\n",
              TimeoutMs));
      break;
    }
  }


  gBS->CloseEvent (TimerEvent);

  return KeyDetected;
}

STATIC
VOID
SfbLogWrite (
  IN CONST CHAR8  *Text,
  IN BOOLEAN       Truncate
  )
{
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *Fs;
  EFI_FILE_PROTOCOL                *Root;
  EFI_FILE_PROTOCOL                *File;
  UINTN                             Size;

  if (mSfbLogVolume == NULL) {
    return;
  }
  if (EFI_ERROR (gBS->HandleProtocol (mSfbLogVolume, &gEfiSimpleFileSystemProtocolGuid,
                                      (VOID **)&Fs))) {
    return;
  }
  if (EFI_ERROR (Fs->OpenVolume (Fs, &Root))) {
    return;
  }
  if (Truncate) {
    if (!EFI_ERROR (Root->Open (Root, &File, L"\\MEMPATCH.BOOT.LOG",
                                EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0))) {
      (VOID)File->Delete (File);
    }
  }
  if (!EFI_ERROR (Root->Open (Root, &File, L"\\MEMPATCH.BOOT.LOG",
                              EFI_FILE_MODE_CREATE | EFI_FILE_MODE_READ |
                                EFI_FILE_MODE_WRITE, 0))) {
    if (!Truncate) {
      (VOID)File->SetPosition (File, MAX_UINT64);
    }
    Size = AsciiStrLen (Text);
    (VOID)File->Write (File, &Size, (VOID *)Text);
    (VOID)File->Flush (File);
    (VOID)File->Close (File);
  }
  (VOID)Root->Close (Root);
}

VOID
SfbBootLog (
  IN CONST CHAR8  *Format,
  ...
  )
{
  CHAR8    Line[256];
  VA_LIST  Marker;

  VA_START (Marker, Format);
  AsciiVSPrint (Line, sizeof (Line), Format, Marker);
  VA_END (Marker);
  SfbLogWrite (Line, FALSE);
}

STATIC
EFI_STATUS
SfbLoadDriver (
  IN  EFI_HANDLE       Volume,
  IN  CONST CHAR16    *Path,
  IN  EFI_HANDLE       Parent,
  OUT EFI_HANDLE      *ImageHandle
  )
{
  EFI_STATUS                       Status;
  EFI_DEVICE_PATH_PROTOCOL        *DevicePath;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs;
  EFI_FILE_PROTOCOL               *Root;
  EFI_FILE_PROTOCOL               *File;
  EFI_FILE_INFO                   *Info;
  UINTN                            InfoSize;
  UINTN                            ReadSize;
  VOID                            *Buffer;

  DevicePath = FileDevicePath (Volume, (CHAR16 *)Path);
  if (DevicePath == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }
  Status = gBS->LoadImage (FALSE, Parent, DevicePath, NULL, 0, ImageHandle);
  if (!EFI_ERROR (Status)) {
    FreePool (DevicePath);
    return Status;
  }

  /* A path-only load of a boot service driver is refused on this platform;
     retry from a buffer while keeping the device path attached. */
  Buffer = NULL;
  Status = gBS->HandleProtocol (Volume, &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs);
  if (EFI_ERROR (Status) || Fs == NULL) {
    FreePool (DevicePath);
    return Status;
  }
  Root = NULL;
  if (EFI_ERROR (Fs->OpenVolume (Fs, &Root))) {
    FreePool (DevicePath);
    return EFI_NOT_FOUND;
  }
  File = NULL;
  Status = Root->Open (Root, &File, (CHAR16 *)Path, EFI_FILE_MODE_READ, 0);
  if (!EFI_ERROR (Status)) {
    Info     = NULL;
    InfoSize = SIZE_OF_EFI_FILE_INFO + 256;
    Info     = AllocateZeroPool (InfoSize);
    if (Info != NULL &&
        !EFI_ERROR (File->GetInfo (File, &gEfiFileInfoGuid, &InfoSize, Info)) &&
        Info->FileSize > 0 && Info->FileSize <= (4 * 1024 * 1024)) {
      ReadSize = (UINTN)Info->FileSize;
      Buffer   = AllocatePool (ReadSize);
      if (Buffer != NULL && !EFI_ERROR (File->Read (File, &ReadSize, Buffer))) {
        Status = gBS->LoadImage (FALSE, Parent, DevicePath, Buffer, ReadSize, ImageHandle);
      }
      if (Buffer != NULL) {
        FreePool (Buffer);
      }
    }
    if (Info != NULL) {
      FreePool (Info);
    }
    File->Close (File);
  }
  (VOID)Root->Close (Root);
  FreePool (DevicePath);
  return Status;
}

STATIC CONST CHAR16 *mMemPatchPaths[] = {
  L"\\efisp\\MemPatchDrv.efi",
  L"\\EFI\\Boot\\MemPatch.efi"
};

/*
 * Starts the resident patch driver from the volume this application was
 * loaded from. The driver hooks LoadImage/StartImage and rewrites the stock
 * LinuxLoader's AVB wrapper in memory, so the loader itself is never
 * replaced. A missing driver is not fatal: the stock loader still boots, it
 * just will not accept a modified init_boot.
 */
/* Loads the resident driver from the volume this menu runs from and leaves it
   in boot services memory. A missing driver is not fatal: the stock loader
   still boots, it just will not accept a modified init_boot. */
STATIC
VOID
SfbInstallMemPatch (VOID)
{
  EFI_STATUS                 Status;
  EFI_LOADED_IMAGE_PROTOCOL *Self;
  EFI_HANDLE                 DriverImage;
  UINTN                      Index;

  Self = NULL;
  if (EFI_ERROR (gBS->HandleProtocol (gImageHandle, &gEfiLoadedImageProtocolGuid, (VOID **)&Self)) ||
      Self == NULL || Self->DeviceHandle == NULL) {
    return;
  }
  if (!mSfbLogStarted) {
    mSfbLogVolume  = Self->DeviceHandle;
    mSfbLogStarted = TRUE;
    SfbLogWrite ("[BOOT] BootMenu started\r\n", TRUE);
  }

  for (Index = 0; Index < ARRAY_SIZE (mMemPatchPaths); Index++) {
    DriverImage = NULL;
    Status = SfbLoadDriver (Self->DeviceHandle, mMemPatchPaths[Index],
                            gImageHandle, &DriverImage);
    if (EFI_ERROR (Status)) {
      SfbBootLog ("[MEMPATCH] load %s: %r\r\n", mMemPatchPaths[Index], Status);
      continue;
    }
    Status = gBS->StartImage (DriverImage, NULL, NULL);
    SfbBootLog ("[MEMPATCH] start %s: %r\r\n", mMemPatchPaths[Index], Status);
    return;
  }
  SfbBootLog ("[MEMPATCH] driver unavailable: %r\r\n", Status);
}

EFI_STATUS EFIAPI  __attribute__ ( (no_sanitize ("safe-stack")))
LinuxLoaderEntry (IN EFI_HANDLE ImageHandle, IN EFI_SYSTEM_TABLE *SystemTable)
{

  EFI_STATUS Status;
  UINT8      MenuRequested;
  UINT64     EntryStartedMs;
  UINT64     EnumerationStartedMs;
  VOID       *SessionGuard;

  SessionGuard = NULL;
  if (!EFI_ERROR (gBS->LocateProtocol (&mSfbSessionGuardGuid, NULL, &SessionGuard))) {
    DEBUG ((EFI_D_INFO, "SFB: boot menu already ran this boot, handing back\n"));
    return EFI_WARN_STALE_DATA;
  }
  {
    EFI_HANDLE  GuardHandle = NULL;
    (VOID)gBS->InstallProtocolInterface (&GuardHandle, &mSfbSessionGuardGuid,
                                         EFI_NATIVE_INTERFACE, NULL);
  }

  EntryStartedMs = GetTimerCountms ();








  DEBUG ((EFI_D_INFO, "Loader Build Info: %a %a\n", __DATE__, __TIME__));
  DEBUG ((EFI_D_VERBOSE, "LinuxLoader Load Address to debug ABL: 0x%llx\n",
         (UINTN)LinuxLoaderEntry & (~ (0xFFF))));
  DEBUG ((EFI_D_VERBOSE, "LinuxLoaderEntry Address: 0x%llx\n",
         (UINTN)LinuxLoaderEntry));

  Status = InitThreadUnsafeStack ();

  if (Status != EFI_SUCCESS) {
    DEBUG ((EFI_D_ERROR, "Unable to Allocate memory for Unsafe Stack: %r\n",
            Status));
    goto stack_guard_update_default;
  }











  AtUiDisableWatchdogs ();
  DEBUG ((EFI_D_INFO, "SFB: watchdogs ready after %Lu ms\n",
          GetTimerCountms () - EntryStartedMs));

  SfbInstallMemPatch ();

  EnumerationStartedMs = GetTimerCountms ();
  Status = EnumeratePartitions ();

  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "LinuxLoader: Could not enumerate partitions: %r\n",
            Status));

  } else {
    UpdatePartitionEntries ();
  }

  DEBUG ((EFI_D_INFO, "SFB: key input ready after %Lu ms, partition scan %Lu ms, generic=%u, window=%u ms\n",
          GetTimerCountms () - EntryStartedMs,
          GetTimerCountms () - EnumerationStartedMs,
          PartitionUsesGenericEnumeration (), BOOT_MENU_KEY_TIMEOUT_MS));
  MenuRequested = WaitForVolumeUpKey (BOOT_MENU_KEY_TIMEOUT_MS);
  DEBUG ((EFI_D_INFO, "SFB: power-on volume-up detected=%u\n", MenuRequested));

  {
    Status = SfbStartFatStack ();
    if (EFI_ERROR (Status)) {
      DEBUG ((EFI_D_ERROR, "Unable to start the FAT stack: %r\n", Status));
    }
    SfbRunStartup ((BOOLEAN)(MenuRequested != 0));

    while (TRUE) {
      if (SfbHandoverRequested ()) {
        Status = EFI_WARN_STALE_DATA;
        goto stack_guard_update_default;
      }
      SfbShowEnteringMenu ();
      if (!SfbRunBootMenu ()) {
        Status = SfbHandoverRequested () ? EFI_WARN_STALE_DATA : EFI_SUCCESS;
        goto stack_guard_update_default;
      }

      SfbShowFastbootMode ();
      DEBUG ((EFI_D_INFO, "Boot menu requested fastboot\n"));


      SfbConfigStoreUnmount ();
      Status = FastbootInitialize ();
      if (Status != EFI_ABORTED && EFI_ERROR (Status)) {
        DEBUG ((EFI_D_ERROR, "Failed to Launch Fastboot App: %d\n", Status));
        goto stack_guard_update_default;
      }

      DEBUG ((EFI_D_INFO, "Fastboot exited to the boot menu\n"));
      SfbDebounceMenuExit ();
      (VOID)SfbConfigStoreMount ();
      (VOID)SfbLoadStoredEntries (SfbEntries ());
    }
  }

#ifdef AUTO_VIRT_ABL
  DEBUG ((EFI_D_INFO, "Rebooting the device.\n"));
  RebootDevice (NORMAL_MODE);
#endif
  DEBUG ((EFI_D_INFO, "Launching fastboot\n"));
  Status = FastbootInitialize ();
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "Failed to Launch Fastboot App: %d\n", Status));
    goto stack_guard_update_default;
  }

stack_guard_update_default:

  __stack_chk_guard = DEFAULT_STACK_CHK_GUARD;

  DeInitThreadUnsafeStack ();

  return Status;
}
