# Runs ON THE BRAIN (sent by `make grow-data`), with a tar of the Mac-side
# backup of all of /data on stdin. Makes /data fill the SD card:
#   1. extend partition 2 to the end of the card (start sector unchanged)
#   2. if the filesystem is smaller than the partition, recreate it with this
#      system's mkfs.ext4 and restore the backup. (Recreating, not resizing:
#      the stock image's ext4 uses features this e2fsprogs cannot check.)
# The tar is read straight into the new filesystem, not staged: /tmp is RAM,
# too small for music and games. The Mac checked the backup is complete.
set -e
DISK=/dev/mmcblk1
PART=${DISK}p2
exec 3<&0 </dev/null                   # the backup; nothing else may read it

grep -q " /data " /proc/mounts || /etc/init.d/S25data start
part_kb=$(( $(cat /sys/class/block/mmcblk1p2/size) / 2 ))
disk_kb=$(( $(cat /sys/class/block/mmcblk1/size) / 2 ))
start_kb=$(( $(cat /sys/class/block/mmcblk1p2/start) / 2 ))
fs_kb=$(df -k /data | awk 'NR == 2 { print $2 }')
need_part=$(( start_kb + part_kb + 1024 < disk_kb ))
need_fs=$(( fs_kb * 10 < part_kb * 9 ))
if [ $need_part = 0 ] && [ $need_fs = 0 ]; then
	echo "grow-data: /data already fills the card"
	df -h /data
	cat <&3 >/dev/null                  # let the Mac's tar finish cleanly
	exit 0
fi

# Nothing may hold /data open (close Notes/Terminal on the device first).
sync
umount /data || { echo "grow-data: /data is busy; close apps on the Brain and retry"; exit 1; }

if [ $need_part = 1 ]; then
	# BusyBox fdisk: delete partition 2 and recreate it at the same start
	# sector, ending at the last sector (the default). The data on it is only
	# touched by the mkfs below. MBR ("dos") table, as on the stock card.
	start=$(cat /sys/class/block/mmcblk1p2/start)
	printf 'd\n2\nn\np\n2\n%s\n\nw\n' "$start" | fdisk "$DISK" >/dev/null
	[ "$(cat /sys/class/block/mmcblk1p2/start)" = "$start" ] || {
		echo "grow-data: partition 2 moved; the backup on the Mac is intact"; exit 1; }
fi

mkfs.ext4 -F -q -L data "$PART"
/etc/init.d/S25data start
if ! grep -q " /data " /proc/mounts; then
	echo "grow-data: new filesystem did not mount; the backup on the Mac is intact"
	exit 1
fi
tar -xf - -C /data <&3 || {
	echo "grow-data: restore failed part-way; the backup on the Mac is intact"; exit 1; }
sync
echo "grow-data: restored all of /data"
df -h /data
