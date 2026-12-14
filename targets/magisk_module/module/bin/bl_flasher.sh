#!/system/bin/sh

if [ -z "$MODDIR" ]; then
  MODDIR=$(CDPATH= cd -- "$(dirname "$0")/.." 2>/dev/null && pwd)
fi
if [ -z "$MODDIR" ]; then
  echo 'ERROR=MODDIR detection failed' >&2
  exit 1
fi

. "$MODDIR/bin/operation_lock.sh" || exit 1
. "$MODDIR/bin/device_check.sh" || exit 1

export MODPATH=$MODDIR
export BINDIR=$MODDIR/bin
export KSU_MODULE=${KSU_MODULE:-gbl_root_hawi}
HAWI_PERSIST=/mnt/vendor/persist
HAWI_DEST=$HAWI_PERSIST/efisp
HAWI_BY_NAME=/dev/block/by-name
HAWI_MENU=/mnt/vendor/qmcs

hawi_trace() { printf '[%s] %s\n' "$(date '+%Y-%m-%d %H:%M:%S')" "$*"; }
hawi_hash() { sha256sum "$1" | awk '{print $1}'; }
hawi_line() { [ -f "$1" ] && IFS= read -r _hawi_line <"$1" && printf '%s\n' "$_hawi_line"; }
hawi_error() {
  printf 'error: %s\n' "$*" >&2
  return 1
}
hawi_current() { case "$(getprop ro.boot.slot_suffix)" in _a) echo _a ;; _b) echo _b ;; *) return 1 ;; esac }
hawi_platform() { gbl_xiaomi_device; }

hawi_is_installed() { [ -s "$HAWI_DEST/boot.efi" ] && { [ -s "$HAWI_MENU/EFI/Boot/bds.efi" ] || [ -s "$HAWI_MENU/EFI/Boot/BootMenu.efi" ]; }; }
hawi_node() {
  case "$1" in qmcs | uefisecapp_a | uefisecapp_b) ;; *) return 1 ;; esac
  [ -b "$HAWI_BY_NAME/$1" ] && readlink -f "$HAWI_BY_NAME/$1"
}
hawi_menu_mounted() (
  node=$(hawi_node qmcs) || exit 1
  while read -r source point type options rest; do
    [ "$(readlink -f "$source" 2>/dev/null)" = "$node" ] || continue
    [ "$point" = "$HAWI_MENU" ] && [ "$type" = vfat ] || exit 1
    case ",$options," in *,rw,*) exit 0 ;; *) exit 1 ;; esac
  done </proc/mounts
  exit 1
)
hawi_menu_check_geometry() (
  geometry=$("$MODDIR/bin/hawi_image" geometry "$HAWI_BY_NAME/qmcs") || exit 1
  geometry=$(printf '%s' "$geometry" | tr -d '\r')
  case "$geometry" in '' | *[!0-9\ ]*) exit 1 ;; esac
  set -- $geometry
  [ "$#" = 4 ] || exit 1
  [ "$1" = "$(blockdev --getss "$HAWI_BY_NAME/qmcs")" ] &&
    [ "$4" -le "$(blockdev --getsize64 "$HAWI_BY_NAME/qmcs")" ] || exit 1
  hawi_trace "qmcs geometry: sector=$1, cluster=$2, clusters=$3, bytes=$4"
  cluster=$2 count=$3
  mounted=$(stat -f -c '%S %b' "$HAWI_MENU") || exit 1
  set -- $mounted
  [ "$#" = 2 ] && [ "$cluster" = "$1" ] && [ "$count" = "$2" ] ||
    hawi_error 'Menu filesystem layout mismatch; restart after restoring matching firmware'
)
hawi_preflight() {
  hawi_trace "Preflight: model=$(getprop ro.product.model), soc=$(getprop ro.soc.model), current=$(hawi_current), build=$(getprop ro.build.version.incremental)"
  [ "$(id -u)" = 0 ] || hawi_error 'Root required' || return 1
  hawi_platform >/dev/null || hawi_error 'Unsupported platform' || return 1
  hawi_current >/dev/null || return 1
  grep -q " $HAWI_PERSIST " /proc/mounts || hawi_error 'persist is not mounted' || return 1
  hawi_menu_mounted || hawi_error 'qmcs must be mounted read-write' || return 1
  [ ! -L "$HAWI_DEST" ] && [ ! -L "$HAWI_MENU/EFI" ] || return 1
  [ -z "$(find "$HAWI_DEST" "$HAWI_MENU/EFI" -type l 2>/dev/null)" ] || hawi_error 'Linked boot files are unsupported' || return 1
  for tool in sha256sum blockdev dd stat sync cp mv mktemp; do command -v "$tool" >/dev/null 2>&1 || return 1; done
  for tool in hawi_ta hawi_image extractfv patch_abl patch_tools; do [ -x "$MODDIR/bin/$tool" ] || hawi_error "Missing tool: $tool" || return 1; done
  hawi_menu_check_geometry
}
hawi_put() (
  source=$1 destination=$2 mode=${3:-0644}
  [ -f "$source" ] && [ ! -L "$destination" ] || exit 1
  hawi_trace "Deploy: $destination, source_sha256=$(hawi_hash "$source")"
  mkdir -p "${destination%/*}" || exit 1
  stage="$destination.hawi-new-$$"
  [ ! -e "$stage" ] && [ ! -L "$stage" ] || exit 1
  trap 'rm -f "$stage"' EXIT
  cp "$source" "$stage" && chmod "$mode" "$stage" && sync || exit 1
  [ "$(hawi_hash "$source")" = "$(hawi_hash "$stage")" ] || exit 1
  mv -f "$stage" "$destination" && sync || exit 1
  [ "$(hawi_hash "$source")" = "$(hawi_hash "$destination")" ] || exit 1
  hawi_trace "File readback verified: $destination"
)
hawi_entries() (
  existing=$1 defaults=$2 output=$3
  if [ -f "$existing" ]; then tr -d '\r' <"$existing" >"$output" || exit 1; else : >"$output"; fi
  while IFS= read -r line || [ -n "$line" ]; do
    line=$(printf '%s' "$line" | tr -d '\r')
    [ -n "$line" ] || continue
    path=${line#*:}
    if ! sed -n '/^[#;]/!s/^[^:]*://p' "$output" | grep -Fxq "$path"; then printf '\n%s\n' "$line" >>"$output" || exit 1; fi
  done <"$defaults"
)
hawi_prepare_tools() {
  mkdir -p "$HAWI_WORK/efisp/tools" || return 1
  hawi_entries "$HAWI_DEST/BOOTENTRIES" "$MODDIR/efisp/BOOTENTRIES" "$HAWI_WORK/efisp/BOOTENTRIES" || return 1
  hawi_entries "$HAWI_DEST/tools/ENTRIES" "$MODDIR/efisp/tools/ENTRIES" "$HAWI_WORK/efisp/tools/ENTRIES" || return 1
  for name in RebootTools BLTools ArbTools; do
    [ -s "$MODDIR/efisp/tools/$name.efi" ] && cp "$MODDIR/efisp/tools/$name.efi" "$HAWI_WORK/efisp/tools/" || return 1
  done
  if [ -e "$HAWI_DEST/settings.fat" ]; then
    if ! "$MODDIR/bin/hawi_image" check-settings "$HAWI_DEST/settings.fat"; then
      "$MODDIR/bin/hawi_image" repair-settings "$HAWI_DEST/settings.fat" "$HAWI_WORK/efisp/settings.fat" &&
        "$MODDIR/bin/hawi_image" check-settings "$HAWI_WORK/efisp/settings.fat" || return 1
      hawi_trace "Settings records restored; existing menu files preserved"
    fi
  else
    "$MODDIR/bin/hawi_image" settings "$HAWI_WORK/efisp/settings.fat" || return 1
  fi
  if [ ! -s "$HAWI_DEST/MENU.ID" ]; then cat /proc/sys/kernel/random/uuid >"$HAWI_WORK/efisp/MENU.ID" || return 1; fi
}
hawi_prepare_entry() {
  hawi_target=$1
  hawi_block=$(hawi_node "uefisecapp$hawi_target") || hawi_error "Missing uefisecapp$hawi_target block device" || return 1
  HAWI_ENTRY_BEFORE=$(hawi_hash "$hawi_block") || return 1
  hawi_trace "UefiSecApp input: $hawi_block, bytes=$(blockdev --getsize64 "$hawi_block"), sha256=$HAWI_ENTRY_BEFORE"
  dd if="$hawi_block" of="$HAWI_WORK/input.img" bs=4M >/dev/null 2>&1 || return 1
  [ "$(hawi_hash "$HAWI_WORK/input.img")" = "$HAWI_ENTRY_BEFORE" ] || return 1
  "$MODDIR/bin/hawi_ta" "$HAWI_WORK/input.img" "$HAWI_WORK/uefisecapp.img" || return 1
  [ "$(stat -c %s "$HAWI_WORK/uefisecapp.img")" = "$(blockdev --getsize64 "$hawi_block")" ] || return 1
  hawi_trace "UefiSecApp output: sha256=$(hawi_hash "$HAWI_WORK/uefisecapp.img")"
  rm -f "$HAWI_WORK/input.img"
}
hawi_prepare_loader() {
  hawi_target=$1
  hawi_input="$HAWI_BY_NAME/android_esp$hawi_target"
  [ -b "$hawi_input" ] || hawi_input="$HAWI_BY_NAME/abl$hawi_target"
  [ -b "$hawi_input" ] || hawi_error "Missing android_esp$hawi_target or abl$hawi_target block device" || return 1
  hawi_trace "Loader input: $hawi_input, bytes=$(blockdev --getsize64 "$hawi_input"), sha256=$(hawi_hash "$hawi_input")"
  mkdir "$HAWI_WORK/loader" || return 1
  "$MODDIR/bin/extractfv" -o "$HAWI_WORK/loader" "$hawi_input" || return 1
  hawi_trace "Extracted LinuxLoader.efi: bytes=$(stat -c %s "$HAWI_WORK/loader/LinuxLoader.efi"), sha256=$(hawi_hash "$HAWI_WORK/loader/LinuxLoader.efi")"
  "$MODDIR/bin/patch_abl" "$HAWI_WORK/loader/LinuxLoader.efi" "$HAWI_WORK/efisp/boot.efi" || return 1
  hawi_trace "Patched boot.efi: bytes=$(stat -c %s "$HAWI_WORK/efisp/boot.efi"), sha256=$(hawi_hash "$HAWI_WORK/efisp/boot.efi")"
  rm -rf "$HAWI_WORK/loader"
}
hawi_write_entry() (
  node=$(hawi_node "uefisecapp$1") || exit 1
  current=$(hawi_hash "$node")
  [ "$current" = "$HAWI_ENTRY_BEFORE" ] || hawi_error 'Target changed during preparation' || exit 1
  hawi_trace "Writing UefiSecApp: $node"
  original_ro=$(blockdev --getro "$node") || exit 1
  case "$original_ro" in 0 | 1) ;; *) exit 1 ;; esac
  trap 'if [ "$original_ro" = 1 ]; then blockdev --setro "$node" || exit 1; fi' EXIT
  blockdev --setrw "$node" && dd if="$HAWI_WORK/uefisecapp.img" of="$node" bs=4M conv=fsync >/dev/null 2>&1 && sync || exit 1
  [ "$(hawi_hash "$node")" = "$(hawi_hash "$HAWI_WORK/uefisecapp.img")" ] || { hawi_error 'Entry readback mismatch'; exit 1; }
  hawi_trace "Partition readback verified: $node, sha256=$(hawi_hash "$node")"
)
hawi_apply_files() {
  hawi_menu_mounted && hawi_menu_check_geometry || return 1
  for hawi_file in BOOTENTRIES MENU.ID settings.fat boot.efi tools/ENTRIES tools/RebootTools.efi tools/BLTools.efi tools/ArbTools.efi; do
    [ -f "$HAWI_WORK/efisp/$hawi_file" ] || continue
    if [ "$hawi_file" = boot.efi ] && [ -f "$HAWI_DEST/boot.efi" ]; then
      hawi_trace "Backing up boot.efi: sha256=$(hawi_hash "$HAWI_DEST/boot.efi")"
      mv -f "$HAWI_DEST/boot.efi" "$HAWI_DEST/boot_backup.efi" || return 1
      if ! hawi_put "$HAWI_WORK/efisp/boot.efi" "$HAWI_DEST/boot.efi"; then
        if ! mv -f "$HAWI_DEST/boot_backup.efi" "$HAWI_DEST/boot.efi"; then
          hawi_error 'boot.efi restore failed; boot_backup.efi retained'
        fi
        return 1
      fi
    else
      hawi_put "$HAWI_WORK/efisp/$hawi_file" "$HAWI_DEST/$hawi_file" || return 1
    fi
  done
  hawi_put "$MODDIR/bds.efi" "$HAWI_MENU/EFI/Boot/bds.efi" || return 1
  sync
}
hawi_sync_menu_name() (
  legacy=0 unknown=0
  for slot in _a _b; do
    [ -b "$HAWI_BY_NAME/uefisecapp$slot" ] || continue
    reference=$("$MODDIR/bin/hawi_ta" --menu-path "$HAWI_BY_NAME/uefisecapp$slot") || {
      unknown=1
      continue
    }
    reference=$(printf '%s' "$reference" | tr -d '\r')
    case "$reference" in legacy) legacy=1 ;; bds | none) ;; *) unknown=1 ;; esac
  done
  if [ "$legacy" = 1 ]; then
    hawi_put "$MODDIR/bds.efi" "$HAWI_MENU/EFI/Boot/BootMenu.efi" || exit 1
  elif [ "$unknown" = 0 ]; then
    rm -f "$HAWI_MENU/EFI/Boot/BootMenu.efi" || exit 1
  fi
  sync
)
hawi_run() (
  hawi_action=$1 hawi_target=$2
  case "$hawi_target" in _a | _b) ;; *) exit 1 ;; esac
  case "$hawi_action" in install | ota | entry | debug | debug-entry | menu) ;; *) exit 1 ;; esac
  hawi_trace "Operation: $hawi_action, target=$hawi_target"
  hawi_preflight || exit 1
  if [ "$hawi_action" = entry ] && [ ! -s "$HAWI_MENU/EFI/Boot/bds.efi" ]; then
    hawi_error 'Update qmcs before writing the renamed entry'
    exit 1
  fi
  umask 077
  mkdir -p "$MODDIR/tmp" || exit 1
  HAWI_WORK=$(mktemp -d "$MODDIR/tmp/work.XXXXXX") || exit 1
  trap 'rm -rf "$HAWI_WORK"' EXIT
  trap 'exit 1' INT TERM HUP
  if [ "$hawi_action" != menu ]; then hawi_prepare_entry "$hawi_target" || exit 1; fi
  hawi_update_files=1
  case "$hawi_action" in entry | debug-entry) hawi_update_files=0 ;; esac
  if [ "$hawi_update_files" = 1 ]; then
    hawi_prepare_tools || exit 1
    if [ "$hawi_action" != menu ]; then hawi_prepare_loader "$hawi_target" || exit 1; fi
  fi
  case "$hawi_action" in debug | debug-entry)
    cp "$HAWI_WORK/uefisecapp.img" "$MODDIR/tmp/uefisecapp.img" || exit 1
    if [ "$hawi_update_files" = 1 ]; then
      mkdir -p "$MODDIR/tmp/efisp" && cp -r "$HAWI_WORK/efisp/." "$MODDIR/tmp/efisp/" || exit 1
    fi
    exit 0
    ;;
  esac
  if [ "$hawi_update_files" = 1 ]; then hawi_apply_files || exit 1; fi
  if [ "$hawi_action" != menu ]; then hawi_write_entry "$hawi_target" || exit 1; fi
  if [ "$hawi_update_files" = 1 ]; then hawi_sync_menu_name || exit 1; fi
  rm -f "$HAWI_DEST/.ota-hawi_a" "$HAWI_DEST/.ota-hawi_b" \
    "$HAWI_DEST/secure_fastboot.efi" "$HAWI_DEST/DRIVER.LIST" "$HAWI_DEST/MemPatchDrv.efi" \
    "$HAWI_MENU/EFI/Boot/DRIVER.LIST" "$HAWI_MENU/EFI/Boot/MemPatchDrv.efi" || exit 1
  printf 'Boot files verified; target=%s\n' "$hawi_target"
)

USER_LANG=$(ksud module config get user_lang 2>/dev/null)
case "$USER_LANG" in zh | en) ;; *) USER_LANG=$(hawi_line "$MODDIR/tmp/language") ;; esac
case "$USER_LANG" in
zh | en) ;;
*)
  case "$(sed -n 's/^name=//p' "$MODDIR/module.prop")" in
  '假回锁' | '伪回锁') USER_LANG=zh ;;
  'Fake BL EFISP') USER_LANG=en ;;
  esac
  ;;
esac
case "$USER_LANG" in
zh | en) LANG=$USER_LANG ;;
*)
  SYSTEM_LOCALE=$(getprop persist.sys.locale 2>/dev/null)
  [ -n "$SYSTEM_LOCALE" ] || SYSTEM_LOCALE=$(getprop ro.product.locale 2>/dev/null)
  case "$SYSTEM_LOCALE" in
  zh*) LANG=zh ;;
  *) LANG=en ;;
  esac
  ;;
esac

if [ "$LANG" = "zh" ]; then
  TEXT_IDLE="等待操作"
  TEXT_NO_SLOT="无法识别当前槽位"
  TEXT_CURRENT_SLOT_LABEL="当前槽位"
  TEXT_TARGET_SLOT_LABEL="目标槽位"
  TEXT_FLASHING="正在处理，目标槽位"
  TEXT_PATCH_ONLY="正在修补目标槽 UefiSecApp"
  TEXT_DEBUG_MODE="正在生成预览文件"
  TEXT_DEBUG_DONE="文件已生成，保存在模块 tmp"
  TEXT_PATCH_FAILED="补丁应用失败"
  TEXT_UPDATING_BDS_TOOLS="正在更新菜单"
  TEXT_BDS_TOOLS_OK="BDS 已写入 qmcs 目录，efisp 工具已更新"
  TEXT_SET_RW_FAILED="分区设置可写失败"
  TEXT_ALL_OK="Hawi 修补与读回校验完成"
  TEXT_BUSY="任务正在运行"
  TEXT_LOG_CLEARED="日志已清空"
  TEXT_PATCH_START="分区修补任务运行中"
  TEXT_PATCH_FIRST_STAGE_START="修补 first-stage（init_boot）"
  TEXT_PATCH_FIRST_STAGE_DONE="first-stage 修补完成"
  TEXT_PATCH_VENDORBOOT_START="屏蔽 oplus_secure_guard_new（vendor_boot）"
  TEXT_PATCH_VENDORBOOT_DONE="oplus_secure_guard_new（vendor_boot）屏蔽完成"
  TEXT_PATCH_DEBUG_SAVE="调试模式：跳过实际刷写"
  TEXT_PATCH_NO_SELECTED="未勾选任何需要修补的分区"
  TEXT_PATCH_ERR="分区修补出错"
  TEXT_PATCH_DONE="分区修补任务已完成"
  TEXT_BIN_NOT_FOUND="修补文件未找到"
  TEXT_PATCH_SLOT="目标槽位"
else
  TEXT_IDLE="Waiting"
  TEXT_NO_SLOT="Cannot detect current slot"
  TEXT_CURRENT_SLOT_LABEL="Current slot"
  TEXT_TARGET_SLOT_LABEL="Target slot"
  TEXT_FLASHING="Working on slot"
  TEXT_PATCH_ONLY="Patching target-slot UefiSecApp"
  TEXT_DEBUG_MODE="Preparing preview files"
  TEXT_DEBUG_DONE="Debug task completed"
  TEXT_PATCH_FAILED="Patch failed"
  TEXT_UPDATING_BDS_TOOLS="Updating menu"
  TEXT_BDS_TOOLS_OK="BDS written to the qmcs directory; efisp tools updated"
  TEXT_SET_RW_FAILED="setrw failed"
  TEXT_ALL_OK="Hawi patching and readback verification completed"
  TEXT_BUSY="Task running"
  TEXT_LOG_CLEARED="Log cleared"
  TEXT_PATCH_START="Partition patch task running"
  TEXT_PATCH_FIRST_STAGE_START="Patch first-stage (init_boot)"
  TEXT_PATCH_FIRST_STAGE_DONE="First-stage patched"
  TEXT_PATCH_VENDORBOOT_START="Block oplus_secure_guard_new (vendor_boot)"
  TEXT_PATCH_VENDORBOOT_DONE="oplus_secure_guard_new (vendor_boot) blocked"
  TEXT_PATCH_DEBUG_SAVE="Debug mode: skip actual flash"
  TEXT_PATCH_NO_SELECTED="No partition selected for patching"
  TEXT_PATCH_ERR="Partition patch error"
  TEXT_PATCH_DONE="Partition patch task completed"
  TEXT_BIN_NOT_FOUND="Binary not found"
  TEXT_PATCH_SLOT="Target slot"
fi

RUNTIME_DIR="$MODDIR/tmp"
BY_NAME_DIR="/dev/block/by-name"
PERSIST_MNT="/mnt/vendor/persist"
LOG_FILE="$RUNTIME_DIR/flash.log"
COMMAND_LOG="$RUNTIME_DIR/command.log"
STATE_FILE="$RUNTIME_DIR/state"
MESSAGE_FILE="$RUNTIME_DIR/message"
UPDATED_FILE="$RUNTIME_DIR/updated"
TASK_FILE="$RUNTIME_DIR/task_id"
PID_FILE="$RUNTIME_DIR/flash.pid"
LOCK_DIR="$RUNTIME_DIR/flash.lock"
export PATH=/data/adb/ksu/bin:/system/bin:/system/xbin:$PATH
RUNTIME_READY=0

timestamp() { date '+%Y-%m-%d %H:%M:%S'; }
read_line() { [ -f "$1" ] && IFS= read -r _line <"$1" && printf "%s\n" "$_line"; }
emit() { printf "%s\n" "$1"; }

ensure_runtime() {
  [ "$RUNTIME_READY" = "1" ] && return
  (
    umask 077
    mkdir -p "$RUNTIME_DIR"
  ) || return 1
  [ -f "$LOG_FILE" ] || : >"$LOG_FILE"
  [ -f "$STATE_FILE" ] || echo idle >"$STATE_FILE"
  [ -f "$MESSAGE_FILE" ] || echo "$TEXT_IDLE" >"$MESSAGE_FILE"
  [ -f "$UPDATED_FILE" ] || timestamp >"$UPDATED_FILE"
  [ -f "$TASK_FILE" ] || echo 0 >"$TASK_FILE"
  RUNTIME_READY=1
}

write_state() {
  ensure_runtime
  echo "$1" >"$STATE_FILE"
  echo "$2" >"$MESSAGE_FILE"
  timestamp >"$UPDATED_FILE"
}

write_log() {
  ensure_runtime
  echo "[$(timestamp)] $*" >>"$LOG_FILE"
}

log_failure_reason() {
  _failure_label="$1"
  _failure_file="$2"
  _failure_reason=""
  if [ -s "$_failure_file" ]; then
    _failure_reason=$(sed '/^[[:space:]]*$/d' "$_failure_file" | tail -n 1 | tr '\r\n' ' ' | cut -c 1-240)
  fi
  if [ -n "$_failure_reason" ]; then
    write_log "$_failure_label: $_failure_reason"
  else
    write_log "$_failure_label"
  fi
}

run_quiet() (
  _quiet_failure="$1"
  shift
  : >"$COMMAND_LOG"
  "$@" >"$COMMAND_LOG" 2>&1
  _quiet_result=$?
  [ ! -s "$COMMAND_LOG" ] || cat "$COMMAND_LOG" >>"$LOG_FILE"
  if [ "$_quiet_result" -ne 0 ]; then
    log_failure_reason "$_quiet_failure" "$COMMAND_LOG"
  fi
  rm -f "$COMMAND_LOG"
  return "$_quiet_result"
)

detect_current_slot() {
  case "$(getprop ro.boot.slot_suffix 2>/dev/null)" in
  _a) echo _a ;;
  _b) echo _b ;;
  *) return 1 ;;
  esac
}

other_slot() {
  case "$1" in
  _a) echo _b ;;
  _b) echo _a ;;
  *) return 1 ;;
  esac
}

slot_suffix_to_letter() {
  echo "${1#_}"
}

partition_path() { echo "$BY_NAME_DIR/$1$2"; }

set_partition_writable() {
  _partition="$1"
  if [ ! -b "$_partition" ]; then
    write_log "block device not found: $_partition"
    return 1
  fi

  _attempt=1
  while [ "$_attempt" -le 3 ]; do
    : >"$COMMAND_LOG"
    if blockdev --setrw "$_partition" >"$COMMAND_LOG" 2>&1; then
      rm -f "$COMMAND_LOG"
      return 0
    fi
    sync
    sleep 1
    _attempt=$((_attempt + 1))
  done
  log_failure_reason "$TEXT_SET_RW_FAILED: $_partition" "$COMMAND_LOG"
  rm -f "$COMMAND_LOG"
  return 1
}

current_pid() {
  [ -f "$PID_FILE" ] || return 1
  pid=$(tr -d '[:space:]' <"$PID_FILE")
  case "$pid" in '' | *[!0-9]*) return 1 ;; esac
  kill -0 "$pid" 2>/dev/null && echo "$pid" && return 0
  rm -f "$PID_FILE"
  rmdir "$LOCK_DIR" 2>/dev/null
  return 1
}

cleanup_lock() { rm -rf "$LOCK_DIR" "$PID_FILE" "$COMMAND_LOG" "$RUNTIME_DIR/patch.log"; efi_operation_release; }

print_status() {
  ensure_runtime
  current_slot=$(detect_current_slot)
  target_slot=$(other_slot "$current_slot")
  _state=$(read_line "$STATE_FILE")
  running=0
  pid=""
  case "$_state" in
  success | warning | error) ;;
  *)
    pid=$(current_pid)
    [ -n "$pid" ] && running=1
    ;;
  esac
  _msg=$(read_line "$MESSAGE_FILE")
  _upd=$(read_line "$UPDATED_FILE")
  _task=$(read_line "$TASK_FILE")

  out="CURRENT_SLOT=$current_slot|TARGET_SLOT=$target_slot|RUNNING=$running|PID=$pid|STATE=$_state|MESSAGE=$_msg|UPDATED_AT=$_upd|TASK_ID=$_task|USER_LANG=$LANG|INSTALLED=$(hawi_is_installed && echo 1 || echo 0)"
  emit "$out"
}

validate_patch_args() (
  remaining=$1
  while [ -n "$remaining" ]; do
    case "$remaining" in
    *,*) item=${remaining%%,*}; remaining=${remaining#*,} ;;
    *) item=$remaining; remaining="" ;;
    esac
    case "$item" in
    '' | first_stage=0 | first_stage=1 | vendor_boot=0 | vendor_boot=1 | debug=0 | debug=1 | qmcs=0 | qmcs=1) ;;
    *) write_log 'Unsupported patch option'; return 1 ;;
    esac
  done
)

exec_patch_by_args() (
  arg_str="$1"
  slot_override="$2"
  validate_patch_args "$arg_str" || return 1
  hawi_platform >/dev/null || { write_log 'Unsupported platform'; return 1; }
  gbl_platform hawi >/dev/null || { write_log 'Unsupported chipset platform'; return 1; }
  case ",$arg_str," in
  *,vendor_boot=1,*) gbl_vendor_boot_supported || { write_log 'vendor_boot patch is only available on OnePlus devices'; return 1; } ;;
  esac
  arg_vendor_boot=0
  arg_first_stage=0
  arg_debug=0
  case ",$arg_str," in *,vendor_boot=1,*) arg_vendor_boot=1 ;; esac
  case ",$arg_str," in *,first_stage=1,*) arg_first_stage=1 ;; esac
  case ",$arg_str," in *,debug=1,*) arg_debug=1 ;; esac
  if [ "$arg_vendor_boot" != 1 ] && [ "$arg_first_stage" != 1 ]; then
    write_log "$TEXT_PATCH_NO_SELECTED"
    return 2
  fi
  target_slot_suffix=${slot_override:-$(detect_current_slot)}
  case "$target_slot_suffix" in _a | _b) ;; *) write_log "$TEXT_NO_SLOT"; return 1 ;; esac
  slot_letter=$(slot_suffix_to_letter "$target_slot_suffix")
  if [ "$arg_first_stage" = 1 ]; then
    write_log "$TEXT_PATCH_FIRST_STAGE_START ($TEXT_PATCH_SLOT: $target_slot_suffix)"
    first_stage_mode=apply
    [ "$arg_debug" != 1 ] || first_stage_mode=debug
    if ! sh "$BINDIR/first_stage.sh" "$target_slot_suffix" "$first_stage_mode" >>"$LOG_FILE" 2>&1; then
      write_log "$TEXT_PATCH_ERR (first-stage)"
      return 1
    fi
    write_log "$TEXT_PATCH_FIRST_STAGE_DONE ($TEXT_PATCH_SLOT: $target_slot_suffix)"
  fi
  if [ "$arg_vendor_boot" = 1 ]; then
    write_log "$TEXT_PATCH_VENDORBOOT_START ($TEXT_PATCH_SLOT: $target_slot_suffix)"
    if [ "$arg_debug" = 1 ]; then
      write_log "$TEXT_PATCH_DEBUG_SAVE"
    else
      patch_partition=$(partition_path vendor_boot "$target_slot_suffix")
      set_partition_writable "$patch_partition" || return 1
      [ -x "$BINDIR/patch_tools" ] || { write_log "$TEXT_BIN_NOT_FOUND: patch_tools"; return 1; }
      cd "$BINDIR" || return 1
      run_quiet "$TEXT_PATCH_ERR" "$BINDIR/patch_tools" patch_vendor "$slot_letter" || return 1
    fi
    write_log "$TEXT_PATCH_VENDORBOOT_DONE ($TEXT_PATCH_SLOT: $target_slot_suffix)"
  fi
)

run_patch() {
  arg_str="$1"

  case ",$arg_str," in
  *,qmcs=1,*)
    current_mode=update-qmcs
    case ",$arg_str," in *,debug=1,*) current_mode=debug ;; esac
    run_flash "$current_mode,$arg_str" current
    return $?
    ;;
  esac

  ensure_runtime
  efi_operation_acquire || { write_state error "$TEXT_BUSY"; return 1; }
  trap efi_operation_release EXIT
  mkdir "$LOCK_DIR" 2>/dev/null || {
    write_log "$TEXT_BUSY"
    exit 1
  }
  echo $$ >"$PID_FILE"
  trap cleanup_lock EXIT
  trap 'exit 1' INT TERM HUP
  : >"$LOG_FILE"

  current_slot=$(detect_current_slot)
  [ -z "$current_slot" ] && {
    write_log "$TEXT_NO_SLOT"
    write_state error "$TEXT_NO_SLOT"
    exit 1
  }
  write_state running "$TEXT_PATCH_START ($TEXT_CURRENT_SLOT_LABEL: $current_slot)"

  exec_patch_by_args "$arg_str"
  res=$?

  if [ $res -eq 1 ]; then
    write_state error "$TEXT_PATCH_ERR"
    exit 1
  elif [ $res -eq 2 ]; then
    write_state error "$TEXT_PATCH_NO_SELECTED"
    exit 1
  fi

  write_log "$TEXT_PATCH_DONE ($TEXT_CURRENT_SLOT_LABEL: $current_slot)"
  write_state success "$TEXT_PATCH_DONE ($TEXT_CURRENT_SLOT_LABEL: $current_slot)"
  exit 0
}

start_patch() {
  ensure_runtime
  [ -n "$(current_pid)" ] && {
    emit "ALREADY_RUNNING=1"
    return
  }
  task_id="$(date +%s)-$$"
  echo "$task_id" >"$TASK_FILE"
  write_state running "$TEXT_PATCH_START"
  setsid sh "$0" patch "$1" >/dev/null 2>&1 </dev/null &
  sleep 1
  if [ -n "$(current_pid)" ]; then
    emit "STARTED=1|TASK_ID=$task_id"
  else
    st=$(read_line "$STATE_FILE")
    [ -n "$st" ] && emit "FINISHED=$st|TASK_ID=$task_id" || emit "STARTED=0"
  fi
}

start_flash() {
  ensure_runtime
  [ -n "$(current_pid)" ] && {
    emit "ALREADY_RUNNING=1"
    return
  }
  task_id="$(date +%s)-$$"
  echo "$task_id" >"$TASK_FILE"
  case "$1" in
  update-bds-tools*) _start_msg="$TEXT_UPDATING_BDS_TOOLS" ;;
  skip-qmcs*) _start_msg="$TEXT_PATCH_ONLY" ;;
  debug*) _start_msg="$TEXT_DEBUG_MODE" ;;
  *) _start_msg="$TEXT_FLASHING" ;;
  esac
  write_state running "$_start_msg"
  setsid sh "$0" flash "$1" >/dev/null 2>&1 </dev/null &
  sleep 1
  if [ -n "$(current_pid)" ]; then
    emit "STARTED=1|TASK_ID=$task_id"
  else
    st=$(read_line "$STATE_FILE")
    [ -n "$st" ] && emit "FINISHED=$st|TASK_ID=$task_id" || emit "STARTED=0"
  fi
}

print_log() { cat "$LOG_FILE"; }
tail_log() { tail -n200 "$LOG_FILE" | awk '{printf "%s@NL@", $0}'; }

clear_log() {
  ensure_runtime
  [ -n "$(current_pid)" ] && {
    emit "BUSY=1"
    return
  }
  : >"$LOG_FILE"
  write_state idle "$TEXT_LOG_CLEARED"
  emit "CLEARED=1"
}

set_language() {
  case "$1" in
  zh)
    _language_name="伪回锁"
    _language_description="修补目标槽 UefiSecApp，更新 qmcs 菜单和 persist/efisp 启动文件"
    ;;
  en)
    _language_name="伪回锁"
    _language_description="Patch target-slot UefiSecApp and update the qmcs menu and persist/efisp boot files"
    ;;
  *) return 1 ;;
  esac
  if command -v ksud >/dev/null 2>&1; then
    ksud module config set user_lang "$1" >/dev/null 2>&1 || true
  fi
  (
    umask 077
    mkdir -p "$RUNTIME_DIR" && printf '%s\n' "$1" >"$RUNTIME_DIR/language"
  ) || return 1
  sed -i "s|^name=.*|name=$_language_name|" "$MODDIR/module.prop" || return 1
  sed -i "s|^description=.*|description=$_language_description|" "$MODDIR/module.prop" || return 1
  emit "LANG=$1"
}

run_flash() {
  mode_full=$1
  target_scope=${2:-other}
  case "$target_scope" in current | other) ;; *) return 1 ;; esac
  base_mode=${mode_full%%,*}
  patch_args=""
  case "$mode_full" in *,*) patch_args=${mode_full#*,} ;; esac
  validate_patch_args "$patch_args" || return 1
  current_slot=$(detect_current_slot)
  target_slot=$(other_slot "$current_slot")
  [ -n "$current_slot" ] && [ -n "$target_slot" ] || return 1
  [ "$target_scope" != current ] || target_slot=$current_slot
  case "$base_mode" in
  install)
    operation=install
    target_slot=$current_slot
    ;;
  update-bds-tools)
    operation=menu
    target_slot=$current_slot
    ;;
  debug)
    operation=debug
    patch_args="$patch_args,debug=1"
    case ",$patch_args," in *,qmcs=0,*) operation=debug-entry ;; esac
    ;;
  update-qmcs) operation=ota ;;
  skip-qmcs) operation=entry ;;
  *) return 1 ;;
  esac
  ensure_runtime
  current_pid >/dev/null 2>&1 || true
  efi_operation_acquire || { write_state error "$TEXT_BUSY"; return 1; }
  trap efi_operation_release EXIT
  mkdir "$LOCK_DIR" 2>/dev/null || {
    emit 'ALREADY_RUNNING=1'
    return 1
  }
  echo $$ >"$PID_FILE"
  trap cleanup_lock EXIT
  trap 'exit 1' INT TERM HUP
  : >"$LOG_FILE"
  write_state running "$TEXT_FLASHING $target_slot"
  hawi_preflight >>"$LOG_FILE" 2>&1 || {
    write_state error "$TEXT_PATCH_FAILED"
    return 1
  }
  if ! hawi_run "$operation" "$target_slot" >>"$LOG_FILE" 2>&1; then
    write_state error "$TEXT_PATCH_FAILED"
    return 1
  fi
  selected_patch=0
  case ",$patch_args," in *,vendor_boot=1,* | *,first_stage=1,*) selected_patch=1 ;; esac
  if [ "$selected_patch" = 1 ]; then
    if ! exec_patch_by_args "$patch_args" "$target_slot"; then
      write_state error "$TEXT_PATCH_ERR"
      return 1
    fi
  fi
  if [ "$operation" = debug ] || [ "$operation" = debug-entry ]; then
    write_state success "$TEXT_DEBUG_DONE"
  elif [ "$operation" = menu ]; then
    write_state success "$TEXT_BDS_TOOLS_OK"
  else
    write_state success "$TEXT_ALL_OK ($TEXT_TARGET_SLOT_LABEL: $target_slot)"
  fi
}

case "$1" in
platform) hawi_platform ;;
status) print_status ;;
install) run_flash install ;;
flash) run_flash "$2" ;;
start) start_flash "$2" ;;
patch) run_patch "$2" ;;
start-patch) start_patch "$2" ;;
log)
  ensure_runtime
  print_log
  ;;
tail)
  ensure_runtime
  tail_log
  ;;
clear-log) clear_log ;;
set-language) set_language "$2" ;;
*) exit 1 ;;
esac
