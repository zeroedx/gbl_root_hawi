#!/system/bin/sh

gbl_platform() (
  expected=$1
  soc=$(getprop ro.soc.model 2>/dev/null | tr '[:lower:]' '[:upper:]')
  soc=${soc%%-*}
  [ -n "$soc" ] || soc=$(getprop ro.board.platform 2>/dev/null | tr '[:lower:]' '[:upper:]')
  case "$soc" in
  SM8845 | SM8850 | SM8850P | CANOE) detected=canoe ;;
  SM8950 | SM8975 | HAWI) detected=hawi ;;
  *) return 1 ;;
  esac
  [ "$detected" = "$expected" ] || return 1
  printf '%s\n' "$soc"
  return 0
)


gbl_xiaomi_device() (
  gbl_platform hawi >/dev/null || return 1
  found=false
  for property in ro.product.manufacturer ro.product.brand ro.product.vendor.manufacturer ro.product.vendor.brand; do
    value=$(getprop "$property" 2>/dev/null | tr '[:upper:]' '[:lower:]')
    case "$value" in *xiaomi*) found=true ;; esac
  done
  [ "$found" = true ] || return 1

  supported_device=false
  for property in ro.product.device ro.product.vendor.device ro.build.product; do
    device=$(getprop "$property" 2>/dev/null | tr '[:upper:]' '[:lower:]')
    case "$device" in
      venice | venice_* | hongkong | hongkong_* | madrid | madrid_*) supported_device=true ;;
    esac
  done
  [ "$supported_device" = true ] || return 1
  gbl_platform hawi
)
