#!/system/bin/sh
# Remove the boot files the installer wrote to firmware. The stock UefiSecApp
# is not restored here: that needs the stock image for the slot, which this
# module does not keep.
MODDIR=${0%/*}
QMCS=/mnt/vendor/qmcs
PERSIST=/mnt/vendor/persist

rm -rf "$MODDIR/tmp"

for path in \
  "$QMCS/EFI/Boot/BootMenu.efi" "$QMCS/EFI/Boot/MemPatch.efi" \
  "$QMCS/MEMPATCH.LOG" "$QMCS/MEMPATCH.BOOT.LOG" "$QMCS/MEMPATCH.OFF" \
  "$PERSIST/efisp/continue.efi" "$PERSIST/efisp/BOOTENTRIES" \
  "$PERSIST/efisp/MENU.ID" "$PERSIST/efisp/settings.fat" \
  "$PERSIST/efisp/tools/ENTRIES" "$PERSIST/efisp/tools/RebootTools.efi" \
  "$PERSIST/efisp/tools/BLTools.efi" "$PERSIST/efisp/tools/ArbTools.efi"; do
  [ -f "$path" ] && [ ! -L "$path" ] && rm -f "$path"
done
sync
rmdir "$PERSIST/efisp/tools" "$PERSIST/efisp" 2>/dev/null
echo "gbl_root_hawi boot files removed"
