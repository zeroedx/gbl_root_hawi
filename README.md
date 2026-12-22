# GBL Root Hawi

[中文](README_zh.md) · [Downloads](https://github.com/zeroedx/gbl_root_hawi/releases/latest) · [Wiki](https://github.com/zeroedx/gbl_root_hawi/wiki) · [Android app](https://github.com/cvhhji/gbl_root_manager)

Bootloader patches, a boot menu, and image tools for Hawi. Adapted from [Canoe](https://github.com/cvhhji/gbl_root_canoe), using the device's own UefiSecApp and the stock Android loader while preserving existing qmcs files. Maintained by zaomi.

```text
Stock UEFI + patched current-slot UefiSecApp
  -> qmcs:/EFI/Boot/BootMenu.efi          (menu, Boot#### in front of the boot order)
       Android  -> persist:/efisp/continue.efi -> back to the stock boot order
       other    -> any EFI application on qmcs or efisp
  -> stock BDS + stock LinuxLoader          (never replaced)
```

On Hawi, **BDS and LinuxLoader are stock files in qmcs**. The menu is a separate application installed next to them, and `qmcs:/EFI/Boot/MemPatch.efi` is a resident driver that patches the stock loader **in memory** while it loads: the AVB wrapper is rewritten to accept a modified `init_boot`, and nothing on disk changes. Because the loader, its signature, and its QTVM setup run untouched, the QTVM attestation chain still completes and face unlock keeps working. An older BDS replacement scheme is not compatible: when the installer finds the replaced BDS an older version left in qmcs, it deletes that file before writing, so the firmware never boots it. Hawi does not downgrade ABL or copy UefiSecApp between slots.

## Compatibility

Platform detection accepts `SM8950` and `SM8975`, without a model whitelist. Root, a compatible UefiSecApp image, and mounted `qmcs` and `persist` filesystems are required. An unlocked bootloader is recommended. Baseband Guard in the kernel can block writes.

A matching SoC alone does not establish firmware compatibility. Image features, partitions, and qmcs geometry are checked before writes. OnePlus-specific patches are optional on other brands, including Xiaomi. The vendor_boot patch remains OnePlus-only.

## Downloads and installation

| Asset | Use |
| --- | --- |
| `magisk_module.zip` | Module and WebUI for KernelSU, Magisk, or APatch |
| `toolkit_windows.zip` | Windows image tools |
| `toolkit_linux.zip` | Linux image tools |
| `toolkit_android.zip` | Standalone Android arm64 tools |

Download from [Releases](https://github.com/zeroedx/gbl_root_hawi/releases/latest). [EFI Manager](https://github.com/cvhhji/gbl_root_manager/releases/latest) can deploy and manage components with root; no module is required first.

The module asks for a language, optional first-stage and vendor_boot patches, then an installation mode. First deployment patches the **current slot's own UefiSecApp**, then writes the menu and the memory-patch driver into qmcs and the handover stub into `persist/efisp`. Module-only updates keep existing menu settings. See [Installation](https://github.com/zeroedx/gbl_root_hawi/wiki/Installation).

## Image tools

Put images from the same device and firmware in the toolkit's `images/` directory:

```text
images/
  uefisecapp.img
  qmcs.img
```

Double-click `build.bat` on Windows, run `bash build.sh` on Linux, or execute `build.sh` in an Android file manager. Each available input is processed; missing inputs are skipped.

Patched `uefisecapp.img` and `qmcs.img` go to the toolkit root; `efisp/` receives `settings.fat`, `continue.efi`, and the tool entries. Repeated runs preserve existing menu settings. Toolkits generate files for manual installation; use the module or app to update mounted phone filesystems. See [Toolkits](https://github.com/zeroedx/gbl_root_hawi/wiki/Toolkits).

## Partition patches and OTA

The first-stage patch changes initial mount verification in `init_boot`, allowing modified checked partitions to be mounted. It supports stock `init` and root's saved `init.real`, preserving the rest of the ramdisk. The vendor_boot patch changes how `oplus_secure_guard_new` is loaded and is **for OnePlus devices only**. Both patches are optional.

After an OTA and before rebooting, patch the other slot's own UefiSecApp. Slot A targets B; B targets A. Update qmcs is enabled by default. Select first-stage and vendor_boot if needed for the new firmware. Both the module and app can repeat the operation and verify each write by readback. See [OTA](https://github.com/zeroedx/gbl_root_hawi/wiki/OTA).

The module does not retain partition-image backups. EFI Manager can export backups to Downloads when its optional switch is enabled; it is off by default.

## Boot menu and files

The menu clears the input queue after partition discovery and checks Volume Up for two seconds. Earlier queued keys are discarded. Normal UFS discovery uses a single BlockIo scan, with legacy UFS queries retained for unresolved LUNs. Unknown physical mappings are not guessed.

Use volume keys to select and the power key to confirm. Android Tools includes Reboot Tools, BL Tools, and ARB Tools. Return, at the bottom of Superfastboot, goes back to the boot menu without rebooting.

| File | Location |
| --- | --- |
| Boot menu | `/mnt/vendor/qmcs/EFI/Boot/BootMenu.efi` |
| Memory-patch driver | `/mnt/vendor/qmcs/EFI/Boot/MemPatch.efi` |
| Handover stub | `persist/efisp/continue.efi` |
| Entries and tools | `persist/efisp/BOOTENTRIES`, `persist/efisp/tools/` |
| Menu settings | `persist/efisp/settings.fat` |
| Patch log | `MEMPATCH.LOG` on the volume the driver runs from |
| Module log | `tmp/flash.log` inside the module |

The stock `qmcs/EFI/Boot/bds.efi` and the LinuxLoader inside it are never written. Booting Android from the menu starts the handover stub, which returns `EFI_WARN_STALE_DATA` so the firmware boot manager falls through to the stock loader.

Normal deployment updates qmcs through its filesystem. Uninstalling the module leaves the deployed firmware and boot files in place.

## Building

Use Linux with GCC, Clang, LLD, LLVM, Make, ZIP, Python 3, `uuid-dev`, `liblzma-dev`, and `libssl-dev`. Windows targets require MinGW-w64; Android targets require the NDK. Device images are not needed to build packages.

```sh
export NDK_PATH=/path/to/android-ndk
python3 -m pip install setuptools tree-sitter-language-pack==1.29.0
make target_magisk_module
```

Other targets: `target_toolkit_windows`, `target_toolkit_linux`, `target_toolkit_android`, and `target_android_app_payload`. See [Building](https://github.com/zeroedx/gbl_root_hawi/wiki/Building).

[Changelog](CHANGELOG.md) · [Contributors](Contributors.md) · [Source notices](NOTICE.md) · [License](LICENSE)
