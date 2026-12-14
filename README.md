# GBL Root Xiaomi 18

A Xiaomi 18-series-focused Fake Relock module based on the Hawi boot chain. This fork retains the Android module and the EFI, image, and patching components required to build it.

## Target scope

- Xiaomi 18 (`venice`): SM8950.
- Xiaomi 18 Pro (`hongkong`): SM8950.
- Xiaomi 18 Pro Max (`madrid`): SM8975.
- Xiaomi 18 Fold (`lhasa`) uses Xiaomi XRING O3 and is outside this project's scope.
- Output: Android arm64 module for KernelSU, Magisk, and APatch.
- No Windows, Linux, or standalone Android host-toolkit packages are produced.
- The module checks vendor, SoC, and device codename. Regional firmware, partition layouts, and UEFI security state still require separate validation.

Adaptation status: module-only packaging and the Xiaomi 18 codename allowlist are in place. Real-device boot-chain validation is still pending. Do not perform partition writes on daily-use devices before that validation is complete.

## Boot chain

```text
Stock UEFI + patched current-slot UefiSecApp
  -> qmcs:/EFI/Boot/bds.efi
  -> persist:/efisp/boot.efi
  -> Android
```

The module uses the device's own UefiSecApp and Android loader. It does not deploy by copying UefiSecApp across slots. BDS resides in the qmcs filesystem, and the patched Android loader resides in persist/efisp.

## Requirements

- Root access.
- Xiaomi vendor identity and one of the target SoC platforms.
- Compatible UefiSecApp, android_esp, and required partitions in the installed firmware.
- qmcs and persist mounted as expected.
- No kernel Baseband Guard blocking the required writes.
- A matching stock firmware package and a tested recovery path.

**Do not install based on SoC alone.** Before any boot-related partition write, verify the exact model, firmware build, partition nodes, image sizes, and readback results. Do not deploy on an unvalidated device.

## Build

Build on Linux with GCC, Clang, LLD, LLVM, Make, ZIP, Python 3, uuid-dev, liblzma-dev, libssl-dev, and Android NDK.

```sh
export NDK_PATH=/path/to/android-ndk
python3 -m pip install tree-sitter-language-pack==1.29.0
make -C submodules/uefi build tools
make target_magisk_module
```

Output:

```text
targets/magisk_module/build/module_android.zip
```

Linux is used only as the source-build environment. This project does not generate or distribute Windows, Linux, or standalone host-toolkit packages.

## License and upstream

This project is derived from Hawi. Original licensing and third-party notices are retained; see [LICENSE](LICENSE) and [NOTICE.md](NOTICE.md).
