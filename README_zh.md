# GBL Root Hawi

[English](README.md) · [下载](https://github.com/zeroedx/gbl_root_hawi/releases/latest) · [使用文档](https://github.com/zeroedx/gbl_root_hawi/wiki) · [Android 应用](https://github.com/cvhhji/gbl_root_manager)

Hawi 平台的伪回锁模块、启动菜单和镜像修补工具。项目从 [Canoe](https://github.com/cvhhji/gbl_root_canoe) 适配，使用原机 UefiSecApp 和原厂 Android 加载器，保留 qmcs 中的原有文件。作者：zaomi。

```text
原厂 UEFI + 修补后的本槽 UefiSecApp
  -> qmcs:/EFI/Boot/BootMenu.efi        （菜单，作为 Boot#### 排在启动顺序最前）
       Android  -> persist:/efisp/continue.efi -> 交回原厂启动顺序
       其他     -> qmcs 或 efisp 中的任意 EFI 程序
  -> 原厂 BDS + 原厂 LinuxLoader         （不会被替换）
```

Hawi 的 **BDS 与 LinuxLoader 都保持原厂状态**。菜单是安装在其旁边的独立程序，`qmcs:/EFI/Boot/MemPatch.efi` 则是常驻驱动：在加载原厂加载器的过程中**直接改写内存**，让 AVB 包装函数放行修改过的 `init_boot`，磁盘上的加载器不动。由于加载器本体、签名校验与 QTVM 初始化都按原样执行，QTVM 认证链依然完整，人脸解锁不受影响。旧的“替换 BDS”方案与此不兼容：安装程序发现 qmcs 里残留的替换 BDS 时会先删掉它再写入，固件不会再启动它。Hawi 不降级 ABL，也不把当前槽的 UefiSecApp 复制到另一槽。

## 适用范围

按芯片平台识别 `SM8950`、`SM8975`，不限制设备型号。设备需要 root、兼容的 UefiSecApp，以及已挂载的 `qmcs` 和 `persist`。请尽量解锁设备 BL 使用；内核中的 Baseband Guard 可能阻止写入。

同芯片不代表所有固件都兼容。工具会检查输入特征、分区和 qmcs 的文件系统几何；无法确认时停止处理。小米等其他品牌跳过一加专用补丁，vendor_boot 修补仍仅限一加。

## 下载与安装

| 文件 | 用途 |
| --- | --- |
| `magisk_module.zip` | KernelSU、Magisk、APatch 模块及 WebUI |
| `toolkit_windows.zip` | Windows 一键镜像修补 |
| `toolkit_linux.zip` | Linux 工具包 |
| `toolkit_android.zip` | Android arm64 独立工具包 |

从 [Release](https://github.com/zeroedx/gbl_root_hawi/releases/latest) 下载。也可安装 [EFI Manager](https://github.com/cvhhji/gbl_root_manager/releases/latest)，获取 root 后直接部署和管理，无需先装模块。

模块安装时依次选择语言、first-stage、vendor_boot，再选择是否首次部署。首次部署处理**当前槽自身的 UefiSecApp**，把菜单与内存补丁驱动写入 qmcs，把引导桩写入 `persist/efisp`。仅更新模块会保留现有菜单设置。具体步骤见 [安装指南](https://github.com/zeroedx/gbl_root_hawi/wiki/Installation)。

## 一键修补工具

把同一设备、同一固件的镜像放入工具包的 `images/`：

```text
images/
  uefisecapp.img
  qmcs.img
```

Windows 双击 `build.bat`；Linux 运行 `bash build.sh`；Android 用支持脚本的文件管理器执行 `build.sh`。**有哪个镜像就处理哪个，没有就跳过**。

输出的 `uefisecapp.img`、`qmcs.img` 在工具包根目录，`efisp/` 中放入 `settings.fat`、`continue.efi` 和工具项。重复执行保留已有菜单设置。工具包只生成文件，手机上自动更新已挂载目录请使用模块或应用。见 [工具包](https://github.com/zeroedx/gbl_root_hawi/wiki/Toolkits)。

## 分区修补与 OTA

first-stage 修补 `init_boot` 中 Android 首次挂载阶段的校验，使修改过、受校验的分区也能挂载。支持官方 `init` 和 root 保存的 `init.real`，保留其余 ramdisk。vendor_boot 修补用于处理 `oplus_secure_guard_new`，**仅限一加设备使用**。两项均可单独选择。

OTA 安装完成、重启前，处理另一槽自身的 UefiSecApp。当前 A 对应目标 B，当前 B 对应目标 A。“更新 qmcs”默认开启；first-stage、vendor_boot 按本次需要勾选。Hawi 的模块和应用均可重新执行，写入后读回校验。见 [OTA 更新](https://github.com/zeroedx/gbl_root_hawi/wiki/OTA)。

模块不保存分区镜像备份。EFI Manager 可在设置中开启备份，默认关闭，开启后导出到下载目录。

## 启动菜单

分区枚举后清空输入队列，检测音量上键 2 秒。提前松开的按键不会保留到检测阶段。Hawi 正常通过一次 BlockIo 扫描识别 UFS；不能确认 LUN 时保留旧 UFS 路径作为后备，不猜测未知物理 LUN。

菜单用音量键选择、电源键确认。Android Tools 中提供 Reboot Tools、BL Tools、ARB Tools；Superfastboot 最下面的“返回”直接回到菜单。见 [菜单与工具](https://github.com/zeroedx/gbl_root_hawi/wiki/Boot-Menu)。

## 文件位置

| 内容 | 位置 |
| --- | --- |
| 启动菜单 | `/mnt/vendor/qmcs/EFI/Boot/BootMenu.efi` |
| 内存补丁驱动 | `/mnt/vendor/qmcs/EFI/Boot/MemPatch.efi` |
| 引导桩 | `persist/efisp/continue.efi` |
| 启动项与工具 | `persist/efisp/BOOTENTRIES`、`persist/efisp/tools/` |
| 菜单设置 | `persist/efisp/settings.fat` |
| 补丁日志 | 驱动所在卷的 `MEMPATCH.LOG` |
| 模块日志 | 模块目录的 `tmp/flash.log` |

原厂 `qmcs/EFI/Boot/bds.efi` 及其内部的 LinuxLoader 不会被写入。从菜单进入 Android 时先运行引导桩，它返回 `EFI_WARN_STALE_DATA`，固件启动管理器据此继续执行启动顺序中的原厂加载器。

正常安装通过文件系统更新 qmcs，不重建整分区。卸载模块只移除管理程序，已部署的启动内容仍保留。

## 从源码构建

使用 Linux，安装 GCC、Clang、LLD、LLVM、Make、ZIP、Python 3、`uuid-dev`、`liblzma-dev` 和 `libssl-dev`。Windows 目标需要 MinGW-w64；Android 目标需要 NDK。

```sh
export NDK_PATH=/path/to/android-ndk
python3 -m pip install setuptools tree-sitter-language-pack==1.29.0
make target_magisk_module
```

其他目标为 `target_toolkit_windows`、`target_toolkit_linux`、`target_toolkit_android` 和 `target_android_app_payload`。构建分发包无需设备镜像。完整说明见 [构建指南](https://github.com/zeroedx/gbl_root_hawi/wiki/Building)。

[更新日志](CHANGELOG.md) · [贡献者](Contributors.md) · [来源](NOTICE.md) · [许可证](LICENSE)
