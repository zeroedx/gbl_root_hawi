#!/system/bin/sh
set -eu
cd "$(dirname "$0")" || exit 1

automatic=0
if [ "$#" = 0 ]; then
  automatic=1
  finish() {
    result=$?
    trap - EXIT
    if [ "$result" != 0 ]; then
      printf '\nPatch failed (%s).\n' "$result"
      [ -z "${out:-}" ] || printf 'Details: %s\n' "$out"
    fi
    if [ -t 0 ]; then printf '\nPress Enter to close...'; read -r reply || true; fi
    exit "$result"
  }
  trap finish EXIT
fi
[ "$#" -le 3 ] || { echo 'Too many arguments'; exit 1; }
ta=${1:-images/uefisecapp.img}
qmcs=${2:-images/qmcs.img}
out=${3:-output}
if [ "$automatic" = 1 ]; then
  [ -f "$ta" ] || ta=-
  [ -f "$qmcs" ] || qmcs=-
  out=.hawi-work-1
  number=1
  while [ -e "$out" ] || [ -L "$out" ]; do number=$((number + 1)); out=".hawi-work-$number"; done
fi
for input in "$ta" "$qmcs"; do
  [ "$input" = - ] || [ -f "$input" ] || { echo "Input not found: $input"; exit 1; }
done
if [ "$ta" = - ] && [ "$qmcs" = - ]; then
  echo 'No supported images found. Put uefisecapp.img or qmcs.img in images, then run build.sh.'
  exit 1
fi
mkdir "$out" || { echo 'Output directory must be new'; exit 1; }
chmod 0700 bin/*
mkdir -p "$out/efisp/tools" "$out/qmcs/EFI/Boot"
cp efisp/BOOTENTRIES efisp/continue.efi "$out/efisp/"
cp -r efisp/tools/. "$out/efisp/tools/"
cp bootmenu.efi "$out/qmcs/EFI/Boot/BootMenu.efi"
cp mempatch.efi "$out/qmcs/EFI/Boot/MemPatch.efi"
./bin/hawi_image settings "$out/efisp/settings.fat"
if [ "$ta" != - ]; then
  ./bin/hawi_ta "$ta" "$out/uefisecapp.img"
else
  echo 'Skipped: uefisecapp.img'
fi
if [ "$qmcs" != - ]; then
  geometry=$(./bin/hawi_image geometry "$qmcs")
  set -- $geometry
  ./bin/hawi_image qmcs "$qmcs" "$1" "$out/qmcs.img" BootMenu.efi=bootmenu.efi MemPatch.efi=mempatch.efi
else
  echo 'Skipped: qmcs.img'
fi
if [ "$automatic" = 1 ]; then
  [ ! -f "$out/uefisecapp.img" ] || mv -f "$out/uefisecapp.img" uefisecapp.img
  mkdir -p efisp
  mv -f "$out/efisp/BOOTENTRIES" "$out/efisp/continue.efi" "$out/efisp/settings.fat" efisp/
  cp -r "$out/efisp/tools/." efisp/tools/
  if [ -f "$out/qmcs.img" ]; then
    mkdir -p qmcs/EFI/Boot
    mv -f "$out/qmcs.img" qmcs.img
    mv -f "$out/qmcs/EFI/Boot/BootMenu.efi" "$out/qmcs/EFI/Boot/MemPatch.efi" qmcs/EFI/Boot/
  fi
  rmdir "$out/efisp/tools" "$out/efisp" "$out/qmcs/EFI/Boot" "$out/qmcs/EFI" "$out/qmcs" "$out" 2>/dev/null || true
  out=.
fi
[ "$ta" = - ] || echo "Completed: $out/uefisecapp.img"
echo "Completed: $out/efisp/settings.fat"
[ "$qmcs" = - ] || echo "Completed: $out/qmcs.img"
