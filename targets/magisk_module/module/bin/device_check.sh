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
