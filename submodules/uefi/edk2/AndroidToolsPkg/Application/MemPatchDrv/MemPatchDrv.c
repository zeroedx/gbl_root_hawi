/** @file
 *  MemPatchDrv - resident boot-service driver that lets the stock LinuxLoader
 *  accept a modified init_boot without changing the loader on disk.
 *
 *  The loader is never replaced: the firmware boots its own copy, and this
 *  driver rewrites two words inside the loaded image. The AVB wrapper is
 *  located by instruction signature, the allow-bit extraction becomes
 *  `mov wRd, #1` and the wrapper's return becomes `mov w0, #0`. Every other
 *  loader path, including the QTVM setup, runs untouched.
 *
 *  LoadImage/StartImage are hooked so the patch lands on whatever image the
 *  firmware loads next. The locator accepts the stock encoding or the value
 *  this driver writes, so a re-run finds the same sites instead of refusing;
 *  a missing or ambiguous signature never writes.
 *
 *  Copyright (c) 2026, contributors to the canoe ABL tree.
 *  SPDX-License-Identifier: BSD-3-Clause
 */

#include <Uefi.h>

#include <Library/ArmLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>

#include <Protocol/DevicePath.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/SimpleFileSystem.h>

#define EFI_MEMORY_ATTRIBUTE_PROTOCOL_GUID \
  { \
    0xf4560cf6, 0x40ec, 0x4b4a, \
    { 0xa1, 0x92, 0xbf, 0x1d, 0x57, 0xd0, 0xb1, 0x89 } \
  }

typedef struct _EFI_MEMORY_ATTRIBUTE_PROTOCOL EFI_MEMORY_ATTRIBUTE_PROTOCOL;

typedef
EFI_STATUS
(EFIAPI *EFI_GET_MEMORY_ATTRIBUTES) (
  IN  EFI_MEMORY_ATTRIBUTE_PROTOCOL  *This,
  IN  EFI_PHYSICAL_ADDRESS            BaseAddress,
  IN  UINT64                          Length,
  OUT UINT64                         *Attributes
  );

typedef
EFI_STATUS
(EFIAPI *EFI_SET_MEMORY_ATTRIBUTES) (
  IN EFI_MEMORY_ATTRIBUTE_PROTOCOL  *This,
  IN EFI_PHYSICAL_ADDRESS            BaseAddress,
  IN UINT64                          Length,
  IN UINT64                          Attributes
  );

typedef
EFI_STATUS
(EFIAPI *EFI_CLEAR_MEMORY_ATTRIBUTES) (
  IN EFI_MEMORY_ATTRIBUTE_PROTOCOL  *This,
  IN EFI_PHYSICAL_ADDRESS            BaseAddress,
  IN UINT64                          Length,
  IN UINT64                          Attributes
  );

struct _EFI_MEMORY_ATTRIBUTE_PROTOCOL {
  EFI_GET_MEMORY_ATTRIBUTES    GetMemoryAttributes;
  EFI_SET_MEMORY_ATTRIBUTES    SetMemoryAttributes;
  EFI_CLEAR_MEMORY_ATTRIBUTES  ClearMemoryAttributes;
};

STATIC EFI_GUID  mMemoryAttributeGuid = EFI_MEMORY_ATTRIBUTE_PROTOCOL_GUID;

/* Loader images are sized like the firmware's LinuxLoader; anything smaller or
   larger is not a candidate and is not scanned. */
#define LOADER_SIZE_MIN  0x20000U
#define LOADER_SIZE_MAX  0x800000U

#define SIG_WINDOW       0x400U

/* Word shapes the locator and the patcher accept. */
#define ALLOW_STOCK      0x12000000U   /* and wRd, wRn, #1 */
#define MOVZ_W_BASE      0x52800000U   /* movz wRd, #imm16 */
#define ALLOW_PATCHED    0x52800020U   /* mov wRd, #1 */
#define RET_MASK         0xFFE0FFFFU   /* mov w0, wN */
#define RET_STOCK        0x2A0003E0U
#define RET_DONE         0x52800000U   /* mov w0, #0 */
#define AVB_MASK_0       0x52800028U   /* mov w8, #1 */
#define AVB_MASK_1       0x52800729U   /* mov w9, #0x39 */

STATIC EFI_IMAGE_LOAD         mOriginalLoadImage;
STATIC EFI_IMAGE_START        mOriginalStartImage;
STATIC BOOLEAN                mHooksInstalled;
STATIC BOOLEAN                mInHook;
STATIC EFI_HANDLE             mLogDevice;
STATIC UINTN                  mLoadSeq;
STATIC UINTN                  mStartSeq;
STATIC UINTN                  mPatchCount;
STATIC BOOLEAN                mPatched;
STATIC BOOLEAN                mScanOnly = TRUE;

/* Kill switch: with this file on the volume the driver was loaded from, the
   loader is only inspected and nothing is written. */
STATIC CONST CHAR16  mDisablePath[] = L"\\MEMPATCH.OFF";

STATIC VOID  UpdateBootServicesCrc (VOID);

STATIC CONST CHAR8  mLoaderTag[] = " androidboot.verifiedbootstate=";
STATIC CONST CHAR8  mAvbTag[]    = "AvbSlotVerify";

STATIC
VOID
MemPatchLog (
  IN CONST CHAR8    *Text,
  IN BOOLEAN         Truncate
  )
{
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *Fs;
  EFI_FILE_PROTOCOL                *Root;
  EFI_FILE_PROTOCOL                *File;
  UINTN                             Size;

  if (mLogDevice == NULL) {
    return;
  }
  if (EFI_ERROR (gBS->HandleProtocol (mLogDevice, &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs))) {
    return;
  }
  if (EFI_ERROR (Fs->OpenVolume (Fs, &Root))) {
    return;
  }
  if (Truncate) {
    if (!EFI_ERROR (Root->Open (Root, &File, L"\\MEMPATCH.LOG",
                                EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0))) {
      (VOID)File->Delete (File);
    }
  }
  if (!EFI_ERROR (Root->Open (Root, &File, L"\\MEMPATCH.LOG",
                              EFI_FILE_MODE_CREATE | EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE,
                              0))) {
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

STATIC
VOID
MemPatchLogPrint (
  IN CONST CHAR8  *Format,
  ...
  )
{
  CHAR8    Line[256];
  VA_LIST  Marker;

  VA_START (Marker, Format);
  AsciiVSPrint (Line, sizeof (Line), Format, Marker);
  VA_END (Marker);
  MemPatchLog (Line, FALSE);
}

STATIC
BOOLEAN
BufferContains (
  IN CONST UINT8  *Buffer,
  IN UINTN         BufferSize,
  IN CONST CHAR8  *Needle
  )
{
  UINTN  NeedleSize;
  UINTN  Index;

  NeedleSize = AsciiStrLen (Needle);
  if (NeedleSize == 0 || NeedleSize > BufferSize) {
    return FALSE;
  }
  for (Index = 0; Index + NeedleSize <= BufferSize; Index++) {
    if (Buffer[Index] == (UINT8)Needle[0] &&
        CompareMem (Buffer + Index, Needle, NeedleSize) == 0) {
      return TRUE;
    }
  }
  return FALSE;
}

STATIC
UINT16
ReadU16 (
  IN CONST UINT8  *Base,
  IN UINTN         Size,
  IN UINTN         Offset,
  OUT BOOLEAN     *Ok
  )
{
  if (Offset > Size || Size - Offset < 2) {
    *Ok = FALSE;
    return 0;
  }
  return (UINT16)(Base[Offset] | (Base[Offset + 1] << 8));
}

STATIC
UINT32
ReadU32 (
  IN CONST UINT8  *Base,
  IN UINTN         Size,
  IN UINTN         Offset,
  OUT BOOLEAN     *Ok
  )
{
  if (Offset > Size || Size - Offset < 4) {
    *Ok = FALSE;
    return 0;
  }
  return (UINT32)Base[Offset] |
         ((UINT32)Base[Offset + 1] << 8) |
         ((UINT32)Base[Offset + 2] << 16) |
         ((UINT32)Base[Offset + 3] << 24);
}

STATIC
UINT32
ReadWord (
  IN CONST UINT8  *Text,
  IN UINTN         Index
  )
{
  return (UINT32)Text[Index * 4] |
         ((UINT32)Text[Index * 4 + 1] << 8) |
         ((UINT32)Text[Index * 4 + 2] << 16) |
         ((UINT32)Text[Index * 4 + 3] << 24);
}

STATIC
BOOLEAN
PeTextSection (
  IN  CONST UINT8  *Image,
  IN  UINTN         ImageSize,
  OUT UINTN        *TextOffset,
  OUT UINTN        *TextSize
  )
{
  BOOLEAN  Ok;
  UINT32   PeOffset;
  UINT16   SectionCount;
  UINT16   OptionalSize;
  UINTN    Optional;
  UINT32   SizeOfImage;
  UINTN    FallbackOffset;
  UINTN    FallbackSize;
  UINTN    Index;

  Ok = TRUE;
  if (ReadU16 (Image, ImageSize, 0, &Ok) != 0x5A4D || !Ok) {
    return FALSE;
  }
  PeOffset = ReadU32 (Image, ImageSize, 0x3C, &Ok);
  if (!Ok || ReadU32 (Image, ImageSize, PeOffset, &Ok) != 0x00004550 || !Ok) {
    return FALSE;
  }
  if (ReadU16 (Image, ImageSize, PeOffset + 4, &Ok) != 0xAA64 || !Ok) {
    return FALSE;
  }
  SectionCount = ReadU16 (Image, ImageSize, PeOffset + 6, &Ok);
  OptionalSize = ReadU16 (Image, ImageSize, PeOffset + 20, &Ok);
  Optional     = (UINTN)PeOffset + 24;
  if (!Ok || ReadU16 (Image, ImageSize, Optional, &Ok) != 0x20B || !Ok) {
    return FALSE;
  }
  SizeOfImage = ReadU32 (Image, ImageSize, Optional + 56, &Ok);
  if (!Ok || SizeOfImage == 0 || SizeOfImage > ImageSize) {
    SizeOfImage = (UINT32)ImageSize;
  }

  FallbackOffset = 0;
  FallbackSize   = 0;
  for (Index = 0; Index < SectionCount; Index++) {
    UINTN   Header;
    UINT32  VirtualSize;
    UINT32  VirtualAddress;
    UINT32  RawSize;
    UINT32  Characteristics;
    UINTN   Length;

    Header = Optional + OptionalSize + Index * 40;
    if (Header > ImageSize || ImageSize - Header < 40) {
      return FALSE;
    }
    VirtualSize     = ReadU32 (Image, ImageSize, Header + 8, &Ok);
    VirtualAddress  = ReadU32 (Image, ImageSize, Header + 12, &Ok);
    RawSize         = ReadU32 (Image, ImageSize, Header + 16, &Ok);
    Characteristics = ReadU32 (Image, ImageSize, Header + 36, &Ok);
    if (!Ok) {
      return FALSE;
    }
    Length = MAX (VirtualSize, RawSize);
    if (Length == 0 || VirtualAddress >= ImageSize || VirtualAddress >= SizeOfImage) {
      continue;
    }
    Length = MIN (Length, SizeOfImage - VirtualAddress);
    Length = MIN (Length, ImageSize - VirtualAddress);
    if (CompareMem (Image + Header, ".text", 5) == 0) {
      *TextOffset = VirtualAddress;
      *TextSize   = Length;
      return TRUE;
    }
    if ((Characteristics & 0x20000000U) != 0 && FallbackOffset == 0) {
      FallbackOffset = VirtualAddress;
      FallbackSize   = Length;
    }
  }
  if (FallbackOffset != 0) {
    *TextOffset = FallbackOffset;
    *TextSize   = FallbackSize;
    return TRUE;
  }
  return FALSE;
}

STATIC
BOOLEAN
IsStockAllow (
  IN UINT32  Word
  )
{
  return (BOOLEAN)((Word & 0xFFFFFC00U) == ALLOW_STOCK);
}

STATIC
BOOLEAN
IsPatchedAllow (
  IN UINT32  Word
  )
{
  return (BOOLEAN)((Word & 0xFFE00000U) == MOVZ_W_BASE && ((Word >> 5) & 0xFFFFU) == 1);
}

STATIC
BOOLEAN
IsReturnWord (
  IN UINT32  Word
  )
{
  return (BOOLEAN)((Word & RET_MASK) == RET_STOCK || Word == RET_DONE);
}

STATIC
BOOLEAN
IsEpilogue (
  IN CONST UINT8  *Text,
  IN UINTN         Index,
  IN UINTN         Words
  )
{
  UINTN  Probe;

  if (Index + 7 >= Words) {
    return FALSE;
  }
  if (!IsReturnWord (ReadWord (Text, Index))) {
    return FALSE;
  }
  if ((ReadWord (Text, Index + 1) & 0xFFC003FFU) != 0x910003FFU) {
    return FALSE;
  }
  if ((ReadWord (Text, Index + 2) & 0xFC000000U) != 0x94000000U) {
    return FALSE;
  }
  if ((ReadWord (Text, Index + 3) & 0xFFC07FFFU) != 0xA8C07BFDU) {
    return FALSE;
  }
  for (Probe = Index + 4; Probe + 1 < Words && Probe <= Index + 8; Probe++) {
    if (ReadWord (Text, Probe) == 0xD50323BFU && ReadWord (Text, Probe + 1) == 0xD65F03C0U) {
      return TRUE;
    }
  }
  return FALSE;
}

typedef enum {
  SigMissing,
  SigFound,
  SigAmbiguous
} SIG_RESULT;

/* One allow site in the whole .text, one epilogue in its window. With Patched
   set the candidate is the `mov wRd, #1` this driver writes and the AVB result
   mask must follow it, which is how a partially patched image is found again. */
STATIC
SIG_RESULT
LocateAllow (
  IN  CONST UINT8  *Text,
  IN  UINTN         TextSize,
  IN  BOOLEAN       Patched,
  OUT UINTN        *AllowOffset,
  OUT UINTN        *ReturnOffset
  )
{
  UINTN  Words;
  UINTN  Index;
  UINTN  Hits;
  UINTN  FoundAllow;
  UINTN  FoundReturn;

  Words = TextSize / 4;
  if (Words < 16) {
    return SigMissing;
  }
  Hits        = 0;
  FoundAllow  = 0;
  FoundReturn = 0;
  for (Index = 0; Index < Words; Index++) {
    UINTN  Low;
    UINTN  High;
    UINTN  Probe;
    UINTN  MaskHits;
    UINTN  EpilogueHits;
    UINTN  Epilogue;

    if (Patched) {
      if (!IsPatchedAllow (ReadWord (Text, Index))) {
        continue;
      }
    } else if (!IsStockAllow (ReadWord (Text, Index))) {
      continue;
    }
    Low  = Index > SIG_WINDOW / 4 ? Index - SIG_WINDOW / 4 : 0;
    High = MIN (Index + SIG_WINDOW / 4, Words - 1);
    MaskHits     = 0;
    EpilogueHits = 0;
    Epilogue     = 0;
    for (Probe = Low; Probe <= High; Probe++) {
      if (Probe + 1 < Words &&
          ReadWord (Text, Probe) == AVB_MASK_0 &&
          ReadWord (Text, Probe + 1) == AVB_MASK_1 &&
          !(Patched && Probe <= Index)) {
        MaskHits++;
      }
      if (IsEpilogue (Text, Probe, Words)) {
        EpilogueHits++;
        Epilogue = Probe;
      }
    }
    if (MaskHits >= 1 && EpilogueHits == 1) {
      Hits++;
      FoundAllow  = Index * 4;
      FoundReturn = Epilogue * 4;
    }
  }
  if (Hits == 1) {
    *AllowOffset  = FoundAllow;
    *ReturnOffset = FoundReturn;
    return SigFound;
  }
  return Hits == 0 ? SigMissing : SigAmbiguous;
}

STATIC
SIG_RESULT
FindSignature (
  IN  CONST UINT8  *Text,
  IN  UINTN         TextSize,
  OUT UINTN        *AllowOffset,
  OUT UINTN        *ReturnOffset
  )
{
  SIG_RESULT  Result;

  Result = LocateAllow (Text, TextSize, FALSE, AllowOffset, ReturnOffset);
  if (Result == SigMissing) {
    Result = LocateAllow (Text, TextSize, TRUE, AllowOffset, ReturnOffset);
  }
  return Result;
}

STATIC
EFI_STATUS
LocateMemoryAttribute (
  OUT EFI_MEMORY_ATTRIBUTE_PROTOCOL  **Protocol
  )
{
  return gBS->LocateProtocol (&mMemoryAttributeGuid, NULL, (VOID **)Protocol);
}

/* Writes one code word, clearing EFI_MEMORY_RO around the write. The word is
   re-read afterwards; a write that does not stick is a failure, never a
   silently unpatched loader. */
STATIC
EFI_STATUS
PatchWord (
  IN EFI_MEMORY_ATTRIBUTE_PROTOCOL  *Attribute,
  IN UINT8                          *Image,
  IN UINTN                           ImageSize,
  IN UINTN                           Offset,
  IN UINT32                          Expected,
  IN UINT32                          Replacement
  )
{
  EFI_STATUS  Status;
  UINT32      *Slot;
  UINT32      Current;
  UINT64      PageStart;
  UINT64      PageEnd;
  UINT64      PageLength;
  UINT64      Attributes;
  BOOLEAN     WasReadOnly;

  if (Offset > ImageSize || ImageSize - Offset < 4) {
    return EFI_BAD_BUFFER_SIZE;
  }
  Slot    = (UINT32 *)(Image + Offset);
  Current = *(volatile UINT32 *)Slot;
  if (Current == Replacement) {
    return EFI_ALREADY_STARTED;
  }
  if (Current != Expected) {
    return EFI_SECURITY_VIOLATION;
  }

  PageStart  = (UINT64)(UINTN)Slot & ~0xFFFULL;
  PageEnd    = ((UINT64)(UINTN)Slot + 4 + 0xFFFULL) & ~0xFFFULL;
  PageLength = PageEnd - PageStart;
  Attributes = 0;
  Status = Attribute->GetMemoryAttributes (Attribute, PageStart, PageLength, &Attributes);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  WasReadOnly = (BOOLEAN)((Attributes & EFI_MEMORY_RO) != 0);
  if (WasReadOnly) {
    Status = Attribute->ClearMemoryAttributes (Attribute, PageStart, PageLength, EFI_MEMORY_RO);
    if (EFI_ERROR (Status)) {
      return Status;
    }
  }

  *(volatile UINT32 *)Slot = Replacement;
  ArmCleanDataCache ();
  ArmInvalidateInstructionCache ();
  Status = (*(volatile UINT32 *)Slot == Replacement) ? EFI_SUCCESS : EFI_DEVICE_ERROR;

  if (WasReadOnly) {
    (VOID)Attribute->SetMemoryAttributes (Attribute, PageStart, PageLength, EFI_MEMORY_RO);
  }
  return Status;
}

STATIC
BOOLEAN
LooksLikeLoader (
  IN CONST UINT8  *Image,
  IN UINTN         ImageSize
  )
{
  if (ImageSize < LOADER_SIZE_MIN || ImageSize > LOADER_SIZE_MAX) {
    return FALSE;
  }
  return (BOOLEAN)(BufferContains (Image, ImageSize, mLoaderTag) &&
                   BufferContains (Image, ImageSize, mAvbTag));
}

STATIC
BOOLEAN
VolumeHasFile (
  IN EFI_HANDLE     Device,
  IN CONST CHAR16  *Path
  )
{
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *Fs;
  EFI_FILE_PROTOCOL                *Root;
  EFI_FILE_PROTOCOL                *File;
  BOOLEAN                           Found;

  if (Device == NULL) {
    return FALSE;
  }
  if (EFI_ERROR (gBS->HandleProtocol (Device, &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs))) {
    return FALSE;
  }
  if (EFI_ERROR (Fs->OpenVolume (Fs, &Root))) {
    return FALSE;
  }
  Found = (BOOLEAN)!EFI_ERROR (Root->Open (Root, &File, (CHAR16 *)Path, EFI_FILE_MODE_READ, 0));
  if (Found) {
    File->Close (File);
  }
  (VOID)Root->Close (Root);
  return Found;
}

/* The patched loader runs with our hook addresses still in the boot services
   table, so the hooks are removed as soon as the write lands. */
STATIC
VOID
RestoreHooks (
  VOID
  )
{
  EFI_TPL  PreviousTpl;

  if (!mHooksInstalled) {
    return;
  }
  PreviousTpl      = gBS->RaiseTPL (TPL_HIGH_LEVEL);
  gBS->LoadImage   = mOriginalLoadImage;
  gBS->StartImage  = mOriginalStartImage;
  UpdateBootServicesCrc ();
  gBS->RestoreTPL (PreviousTpl);
  mHooksInstalled = FALSE;
}

STATIC
VOID
ApplyLoaderPatch (
  IN CONST CHAR8  *Stage,
  IN UINT8        *Image,
  IN UINTN         ImageSize
  )
{
  EFI_STATUS                     Status;
  EFI_MEMORY_ATTRIBUTE_PROTOCOL  *Attribute;
  UINTN                          TextOffset;
  UINTN                          TextSize;
  UINTN                          AllowOffset;
  UINTN                          ReturnOffset;
  SIG_RESULT                     Result;
  UINT32                         AllowWord;
  UINT32                         ReturnWord;
  UINT32                         AllowNew;
  UINTN                          Changed;

  if (!PeTextSection (Image, ImageSize, &TextOffset, &TextSize)) {
    MemPatchLogPrint ("[SKIP %a] base=0x%lx size=0x%lx code=PE_PARSE\r\n",
                      Stage, (UINT64)(UINTN)Image, (UINT64)ImageSize);
    return;
  }
  Result = FindSignature (Image + TextOffset, TextSize, &AllowOffset, &ReturnOffset);
  if (Result != SigFound) {
    MemPatchLogPrint ("[SKIP %a] base=0x%lx size=0x%lx code=%a\r\n",
                      Stage, (UINT64)(UINTN)Image, (UINT64)ImageSize,
                      Result == SigMissing ? "SIG_NO_MATCH" : "SIG_AMBIGUOUS");
    return;
  }
  AllowOffset  += TextOffset;
  ReturnOffset += TextOffset;
  if (AllowOffset + 4 > ImageSize || ReturnOffset + 4 > ImageSize) {
    MemPatchLogPrint ("[SKIP %a] code=RVA_OOB\r\n", Stage);
    return;
  }
  AllowWord  = *(volatile UINT32 *)(Image + AllowOffset);
  ReturnWord = *(volatile UINT32 *)(Image + ReturnOffset);
  if ((!IsStockAllow (AllowWord) && !IsPatchedAllow (AllowWord)) || !IsReturnWord (ReturnWord)) {
    MemPatchLogPrint ("[SKIP %a] code=FP_MISMATCH\r\n", Stage);
    return;
  }
  MemPatchLogPrint ("[SCAN %a] base=0x%lx allow=0x%lx ret=0x%lx allow_word=0x%lx ret_word=0x%lx\r\n",
                    Stage,
                    (UINT64)(UINTN)Image,
                    (UINT64)AllowOffset,
                    (UINT64)ReturnOffset,
                    (UINT64)AllowWord,
                    (UINT64)ReturnWord);
  if (mScanOnly) {
    MemPatchLogPrint ("[SKIP %a] code=SCAN_ONLY\r\n", Stage);
    return;
  }
  Status = LocateMemoryAttribute (&Attribute);
  if (EFI_ERROR (Status) || Attribute == NULL) {
    MemPatchLogPrint ("[SKIP %a] code=NO_MEMATTR\r\n", Stage);
    return;
  }

  AllowNew = IsStockAllow (AllowWord) ? (ALLOW_PATCHED | (AllowWord & 0x1FU)) : AllowWord;
  Changed  = 0;
  Status   = PatchWord (Attribute, Image, ImageSize, AllowOffset, AllowWord, AllowNew);
  if (Status == EFI_SUCCESS) {
    Changed++;
  } else if (Status != EFI_ALREADY_STARTED) {
    MemPatchLogPrint ("[SKIP %a] code=ALLOW_WRITE err=%r\r\n", Stage, Status);
    return;
  }
  Status = PatchWord (Attribute, Image, ImageSize, ReturnOffset, ReturnWord, RET_DONE);
  if (Status == EFI_SUCCESS) {
    Changed++;
  } else if (Status != EFI_ALREADY_STARTED) {
    MemPatchLogPrint ("[SKIP %a] code=RETURN_WRITE err=%r\r\n", Stage, Status);
    return;
  }

  mPatchCount++;
  mPatched = TRUE;
  RestoreHooks ();
  MemPatchLogPrint (
    "[HIT %a #%lu] loader base=0x%lx size=0x%lx changed=%lu allow=0x%lx ret=0x%lx\r\n",
    Stage,
    (UINT64)mPatchCount,
    (UINT64)(UINTN)Image,
    (UINT64)ImageSize,
    (UINT64)Changed,
    (UINT64)AllowOffset,
    (UINT64)ReturnOffset
    );
}

STATIC
VOID
InspectImage (
  IN CONST CHAR8  *Stage,
  IN EFI_HANDLE    ImageHandle
  )
{
  EFI_STATUS                 Status;
  EFI_LOADED_IMAGE_PROTOCOL  *Loaded;
  UINTN                      ImageSize;
  UINT8                      *Image;
  BOOLEAN                    IsLoader;

  if (ImageHandle == NULL || mPatched) {
    return;
  }
  Status = gBS->HandleProtocol (ImageHandle, &gEfiLoadedImageProtocolGuid, (VOID **)&Loaded);
  if (EFI_ERROR (Status) || Loaded == NULL || Loaded->ImageBase == NULL) {
    return;
  }
  Image     = (UINT8 *)(UINTN)Loaded->ImageBase;
  ImageSize = (UINTN)Loaded->ImageSize;
  if (ImageSize < 0x1000) {
    return;
  }
  IsLoader = LooksLikeLoader (Image, ImageSize);
  if (mLoadSeq <= 32 || IsLoader) {
    MemPatchLogPrint ("[%a #%lu] base=0x%lx size=0x%lx loader=%u\r\n",
                      Stage,
                      (UINT64)(Stage[0] == 'L' ? mLoadSeq : mStartSeq),
                      (UINT64)(UINTN)Image,
                      (UINT64)ImageSize,
                      (UINT64)(IsLoader ? 1 : 0));
  }
  if (IsLoader) {
    ApplyLoaderPatch (Stage, Image, ImageSize);
  }
}

STATIC
EFI_STATUS
EFIAPI
MemPatchLoadImage (
  IN  BOOLEAN                    BootPolicy,
  IN  EFI_HANDLE                 ParentImageHandle,
  IN  EFI_DEVICE_PATH_PROTOCOL  *DevicePath,
  IN  VOID                      *SourceBuffer OPTIONAL,
  IN  UINTN                      SourceSize,
  OUT EFI_HANDLE                *ImageHandle
  )
{
  EFI_STATUS  Status;

  Status = mOriginalLoadImage (BootPolicy, ParentImageHandle, DevicePath,
                               SourceBuffer, SourceSize, ImageHandle);
  mLoadSeq++;
  if (!mInHook && !EFI_ERROR (Status) && ImageHandle != NULL) {
    mInHook = TRUE;
    InspectImage ("LOAD", *ImageHandle);
    mInHook = FALSE;
  }
  return Status;
}

STATIC
EFI_STATUS
EFIAPI
MemPatchStartImage (
  IN  EFI_HANDLE  ImageHandle,
  OUT UINTN      *ExitDataSize,
  OUT CHAR16    **ExitData OPTIONAL
  )
{
  if (!mInHook) {
    mInHook = TRUE;
    mStartSeq++;
    InspectImage ("START", ImageHandle);
    mInHook = FALSE;
  }
  return mOriginalStartImage (ImageHandle, ExitDataSize, ExitData);
}

STATIC
VOID
UpdateBootServicesCrc (
  VOID
  )
{
  gBS->Hdr.CRC32 = 0;
  (VOID)gBS->CalculateCrc32 (gBS, gBS->Hdr.HeaderSize, &gBS->Hdr.CRC32);
}

/**
  Entry point of the resident driver: arms the LoadImage/StartImage hooks.

  @param  ImageHandle  Driver image handle.
  @param  SystemTable  Pointer to the system table.

  @retval EFI_SUCCESS  Hooks are installed.
**/
EFI_STATUS
EFIAPI
MemPatchDrvEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS                 Status;
  EFI_LOADED_IMAGE_PROTOCOL  *Loaded;
  EFI_TPL                    PreviousTpl;

  Loaded = NULL;
  Status = gBS->HandleProtocol (ImageHandle, &gEfiLoadedImageProtocolGuid, (VOID **)&Loaded);
  if (!EFI_ERROR (Status) && Loaded != NULL) {
    mLogDevice = Loaded->DeviceHandle;
  }
  if (mHooksInstalled) {
    return EFI_SUCCESS;
  }

  PreviousTpl          = gBS->RaiseTPL (TPL_HIGH_LEVEL);
  mOriginalLoadImage   = gBS->LoadImage;
  mOriginalStartImage  = gBS->StartImage;
  gBS->LoadImage       = MemPatchLoadImage;
  gBS->StartImage      = MemPatchStartImage;
  UpdateBootServicesCrc ();
  gBS->RestoreTPL (PreviousTpl);
  mHooksInstalled = TRUE;

  MemPatchLog ("", TRUE);
  mScanOnly = VolumeHasFile (mLogDevice, mDisablePath);
  MemPatchLogPrint ("[INIT] MemPatchDrv armed: Load=0x%lx Start=0x%lx dev=0x%lx mode=%a\r\n",
                    (UINT64)(UINTN)mOriginalLoadImage,
                    (UINT64)(UINTN)mOriginalStartImage,
                    (UINT64)(UINTN)mLogDevice,
                    mScanOnly ? "scan-only" : "patch");
  if (mScanOnly) {
    MemPatchLogPrint ("[MODE] \\MEMPATCH.OFF present: inspect only, no writes\r\n");
  }
  return EFI_SUCCESS;
}
