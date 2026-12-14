#!/system/bin/sh

umask 077
. "$MODPATH/bin/operation_lock.sh" || abort "Missing operation lock"
. "$MODPATH/bin/device_check.sh" || abort "Missing device checks"
gbl_xiaomi_device >/dev/null || abort "Unsupported device: Xiaomi brand and supported chipset required"
efi_operation_acquire || abort "Another boot component operation is running"
trap efi_operation_release EXIT

SKIPMOUNT=false
case "$ARCH" in arm64) ;; *) abort "Unsupported architecture" ;; esac
MODDIR=$MODPATH
export MODDIR
export KSU_MODULE=gbl_root_hawi
cd "$MODPATH" || abort "Cannot open module directory"
sha256sum -c SHA256SUMS >/dev/null 2>&1 || abort "Module integrity check failed"

read_volume_key() {
  timeout 0.5 getevent -l 2>/dev/null |
    sed -n '/KEY_VOLUMEUP.*DOWN/{s/.*/up/p;q;}; /KEY_VOLUMEDOWN.*DOWN/{s/.*/down/p;q;}'
}
wait_volume_key() {
  while true; do
    keyevent=$(read_volume_key)
    case "$keyevent" in up | down) printf '%s\n' "$keyevent"; return ;; esac
  done
}
run_install_step() {
  : >"$MODPATH/tmp/flash.log"
  "$@" >>"$MODPATH/tmp/install.log" 2>&1
  install_result=$?
  [ ! -s "$MODPATH/tmp/flash.log" ] || cat "$MODPATH/tmp/flash.log" >>"$MODPATH/tmp/install.log"
  return "$install_result"
}
show_patch_failure() {
  if [ -s "$MODPATH/tmp/install.log" ]; then
    sed -n '/error:/p; /ERROR=/p' "$MODPATH/tmp/install.log" | tail -n 1 | cut -c 1-180 | while IFS= read -r line; do
      ui_print "$line"
    done
  fi
  abort "$T_PATCH_FAIL"
}
detect_default_language() {
  saved_language=$(ksud module config get user_lang 2>/dev/null)
  case "$saved_language" in zh | en) echo "$saved_language"; return ;; esac
  saved_language=$(cat /data/adb/modules/gbl_root_hawi/tmp/language 2>/dev/null)
  case "$saved_language" in zh | en) echo "$saved_language"; return ;; esac
  system_locale=$(getprop persist.sys.locale 2>/dev/null)
  [ -n "$system_locale" ] || system_locale=$(getprop ro.product.locale 2>/dev/null)
  case "$system_locale" in zh*) echo zh ;; *) echo en ;; esac
}

LANG=$(detect_default_language)
ui_print "============================================="
ui_print "  Please select language / 请选择语言"
ui_print "  Vol+ = Chinese  |  Vol- = English"
ui_print "  10s keep current / 10秒后保持当前: $LANG"
ui_print "============================================="
language_start=$(date +%s)
while [ "$(($(date +%s) - language_start))" -lt 10 ]; do
  keyevent=$(read_volume_key)
  case "$keyevent" in
  up) LANG=zh; break ;;
  down) LANG=en; break ;;
  esac
done

if [ "$LANG" = zh ]; then
  ui_print "[已选择中文 / Chinese selected]"
  T_MENU="====================================="
  T_VERIFY="- 正在验证芯片平台"
  T_DEVICE_OK="- 芯片平台验证完成："
  T_DEVICE_FAIL="不支持此设备：仅限小米品牌及目标芯片平台"
  T_PERM="- 正在设置权限"
  T_REQUIREMENTS="确保你的内核没有 Baseband Guard，请尽量解锁设备 BL 使用"
  T_SOC="目标设备：Xiaomi 18（venice）、18 Pro（hongkong）、18 Pro Max（madrid）"
  T_FIRST_STAGE_ASK="是否修补 first-stage（init_boot）？"
  T_FIRST_STAGE_YES="音量上 = 修补"
  T_FIRST_STAGE_NO="音量下 = 跳过"
  T_FIRST_STAGE_RUN="- 正在修补当前槽位 first-stage..."
  T_FIRST_STAGE_DONE="first-stage 修补完成"
  T_CHOICE="请选择是否第一次安装伪回锁"
  T_YES="音量上 = 是，安装本槽入口和共享启动文件"
  T_NO="音量下 = 否，只安装 OTA 更新模块"
  T_TIP_YES="UefiSecApp 修补本槽；BDS 写入 qmcs 目录；boot.efi 放入 persist/efisp"
  T_OTA_TIP="OTA 后请在重启前处理另一槽"
  T_INSTALL="- 正在安装启动文件"
  T_UPDATE="- 正在安装 OTA 更新模块"
  T_NO_SLOT="无法识别当前槽位，已中止安装"
  T_PATCH_FAIL="修补失败，已中止安装"
  T_LANGUAGE_FAIL="无法保存语言设置"
  T_DONE="安装完成，请重启系统即可"
else
  ui_print "[English selected / 已选择英文]"
  T_MENU="====================================="
  T_VERIFY="- Verifying chipset platform"
  T_DEVICE_OK="- Chipset platform verified:"
  T_DEVICE_FAIL="Unsupported device: Xiaomi brand and target chipset required"
  T_PERM="- Setting permissions"
  T_REQUIREMENTS="Ensure your kernel has no Baseband Guard; use an unlocked bootloader whenever possible"
  T_SOC="Target devices: Xiaomi 18 (venice), 18 Pro (hongkong), and 18 Pro Max (madrid)"
  T_FIRST_STAGE_ASK="Patch first-stage (init_boot)?"
  T_FIRST_STAGE_YES="Vol+ = Patch"
  T_FIRST_STAGE_NO="Vol- = Skip"
  T_FIRST_STAGE_RUN="- Patching first-stage in the current slot..."
  T_FIRST_STAGE_DONE="First-stage patch completed"
  T_CHOICE="Is this your first installation?"
  T_YES="Vol+ = YES: install the current-slot entry and shared boot files"
  T_NO="Vol- = NO: install the OTA update module only"
  T_TIP_YES="Patch current UefiSecApp; write BDS to qmcs and boot.efi to persist/efisp"
  T_OTA_TIP="After OTA, process the other slot before rebooting"
  T_INSTALL="- Installing boot files"
  T_UPDATE="- Installing the OTA update module"
  T_NO_SLOT="Failed to detect the current slot, installation aborted"
  T_PATCH_FAIL="Patch failed, installation aborted"
  T_LANGUAGE_FAIL="Cannot save language settings"
  T_DONE="Installation completed, please reboot"
fi

ui_print "$T_VERIFY"
model=$(getprop ro.product.model 2>/dev/null)
platform=$(sh "$MODPATH/bin/bl_flasher.sh" platform) || abort "$T_DEVICE_FAIL: $(getprop ro.soc.model) / $(getprop ro.board.platform)"
case "$(getprop ro.boot.slot_suffix 2>/dev/null)" in
_a) current_slot=_a ;;
_b) current_slot=_b ;;
*) abort "$T_NO_SLOT" ;;
esac
ui_print "$T_DEVICE_OK $platform / $model"
ui_print "$T_PERM"
set_perm_recursive "$MODPATH" 0 0 0755 0644
set_perm_recursive "$MODPATH/bin" 0 0 0700 0700
mkdir -p "$MODPATH/tmp" || abort "Cannot create module runtime directory"
: >"$MODPATH/tmp/install.log"
sh "$MODPATH/bin/bl_flasher.sh" set-language "$LANG" >/dev/null || abort "$T_LANGUAGE_FAIL"

ui_print ""
ui_print "$T_MENU"
ui_print "$T_REQUIREMENTS"
ui_print "$T_SOC"
ui_print "$T_MENU"
ui_print ""

ui_print ""
ui_print "$T_FIRST_STAGE_ASK"
ui_print "$T_FIRST_STAGE_YES"
ui_print "$T_FIRST_STAGE_NO"
while true; do
  first_stage_key=$(read_volume_key)
  case "$first_stage_key" in
  up)
    ui_print "$T_FIRST_STAGE_RUN"
    run_install_step sh "$MODPATH/bin/bl_flasher.sh" patch first_stage=1 || show_patch_failure
    ui_print "$T_FIRST_STAGE_DONE"
    break
    ;;
  down) break ;;
  esac
done

ui_print ""
ui_print "$T_MENU"
ui_print "$T_CHOICE"
ui_print "$T_YES"
ui_print "$T_NO"
ui_print "$T_TIP_YES"
ui_print "$T_OTA_TIP"
ui_print "$T_MENU"
if [ "$(wait_volume_key)" = up ]; then
  ui_print "$T_INSTALL"
  run_install_step sh "$MODPATH/bin/bl_flasher.sh" flash install || show_patch_failure
else
  ui_print "$T_UPDATE"
fi


if [ -d /data/adb/gbl-root-hawi ] && [ ! -L /data/adb/gbl-root-hawi ]; then
  rm -rf /data/adb/gbl-root-hawi || abort "Cannot remove old runtime directory"
fi
rm -f "$MODPATH/SHA256SUMS" "$MODPATH/skip_mount" || abort "Cannot finish installation"
rm -rf "$MODPATH/META-INF" || abort "Cannot finish installation"
ui_print ""
ui_print "$T_MENU"
ui_print "$T_DONE"
ui_print "$T_MENU"
