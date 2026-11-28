# Runs ON THE BRAIN (sent by `make deploy`): read a tar of boot files on stdin,
# install them on the SD card's boot partition, then reboot.
# Each replaced file is kept as <name>.prev for a manual rollback from the Mac.
set -e
# Default: kernel + device trees + uEnv.txt; `make deploy-uboot` sets FILES=edsh5exe.bin.
FILES=${FILES:-"zImage-deck imx28-pwsh5-deck.dtb imx28-pwsh5-deck-otg.dtb uEnv.txt"}
BOOT=/dev/mmcblk1p1
MNT=/mnt/boot

stage=$(mktemp -d)
tar -xf - -C "$stage"
for f in $FILES; do
	[ -s "$stage/$f" ] || { echo "deploy: $f missing from upload, nothing changed"; exit 1; }
done

mkdir -p "$MNT"
mount -t vfat "$BOOT" "$MNT"
trap 'umount "$MNT" 2>/dev/null' EXIT
# The partition is small (63 MB): make room by dropping the previous
# rollback copies and any leftovers of a failed deploy. The current files stay
# until the swap below, and then become the new .prev.
for f in $FILES; do
	rm -f "$MNT/$f.prev" "$MNT/$f.new"
done
for f in $FILES; do
	cp "$stage/$f" "$MNT/$f.new"
done
sync
# Only swap once every new file is fully written.
for f in $FILES; do
	[ -e "$MNT/$f" ] && mv -f "$MNT/$f" "$MNT/$f.prev"
	mv "$MNT/$f.new" "$MNT/$f"
done
sync
umount "$MNT"
trap - EXIT
rm -rf "$stage"

echo "deploy: installed $FILES; rebooting"
(sleep 1; reboot) >/dev/null 2>&1 &
