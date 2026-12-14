# GBL Root Xiaomi 18

小米 18 系列专用的 Hawi 启动链伪回锁模块。项目基于 [cvhhji/gbl_root_hawi](https://github.com/cvhhji/gbl_root_hawi)，仅保留 Android 端模块及其构建所需的 EFI、镜像和修补组件。

## 目标范围

- 小米 18（`venice`）：SM8950。
- 小米 18 Pro（`hongkong`）：SM8950。
- 小米 18 Pro Max（`madrid`）：SM8975。
- 小米 18 Fold（`lhasa`）使用玄戒 O3，不在本项目支持范围内。
- 仅构建 KernelSU、Magisk、APatch 可安装的 Android arm64 模块。
- 不提供 Windows、Linux 或独立 Android PC/命令行工具包。
- 模块通过品牌、SoC 和设备代号三重检查。不同地区固件、分区布局及 UEFI 安全状态仍须逐一验证。

当前适配状态：模块裁剪和机型白名单已建立，尚未完成小米 18 系列实机启动链验证。未完成验证前不得在日常设备上执行分区写入。

## 启动链路

```text
Stock UEFI + patched current-slot UefiSecApp
  -> qmcs:/EFI/Boot/bds.efi
  -> persist:/efisp/boot.efi
  -> Android
```

模块使用设备自身的 UefiSecApp 和 Android Loader，不通过跨槽复制 UefiSecApp 的方式部署。BDS 位于 qmcs 文件系统，修补后的 Android Loader 位于 persist/efisp。

## 安装前提

- 已取得 root 权限。
- 设备为目标 Xiaomi 品牌设备，SoC 为受支持的平台。
- 当前固件提供兼容的 UefiSecApp、android_esp 和所需分区。
- qmcs 与 persist 文件系统已按预期挂载。
- 内核没有阻止相关分区写入的 Baseband Guard。
- 已准备可用的原厂固件和完整恢复手段。

**不要仅凭 SoC 型号安装。** 任何启动分区写入前，必须确认机型、固件版本、分区节点、镜像尺寸和读回结果。未经实机验证的设备不应执行部署。

## 构建

在 Linux 构建环境中安装 GCC、Clang、LLD、LLVM、Make、ZIP、Python 3、uuid-dev、liblzma-dev、libssl-dev，以及 Android NDK。

```sh
export NDK_PATH=/path/to/android-ndk
python3 -m pip install tree-sitter-language-pack==1.29.0
make -C submodules/uefi build tools
make target_magisk_module
```

构建产物：

```text
targets/magisk_module/build/module_android.zip
```

Linux 仅作为源码构建环境；项目不生成或分发 Linux、Windows 主机工具包。

## 许可与上游

本项目基于 Hawi 上游修改，保留原项目许可及第三方组件声明。请查看 [LICENSE](LICENSE) 和 [NOTICE.md](NOTICE.md)。
