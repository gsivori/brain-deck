# What was trimmed from the image

Removed on 2026-11-08 to shrink the initramfs (26.5 → 24.3 MB) and speed up
boot. Everything here can be brought back; see "Restoring" below.

## util-linux programs (`BR2_PACKAGE_UTIL_LINUX_BINARIES`)

The util-linux "basic set" installed 55 programs (about 2.5 MB). Only its
libraries are kept (`libblkid`, `libmount`, `libuuid`, ...), because
e2fsprogs and GLib need them.

**Still available, from BusyBox** (a smaller version of the same command):

blkid, dmesg, fdisk, flock, fsfreeze, fstrim, getopt, hexdump, linux32,
linux64, mkswap, readprofile, renice, setarch, setsid, swapoff, swapon

**Gone** (no replacement on the device):

| Kind | Programs |
|---|---|
| Disks and partitions | sfdisk, cfdisk, lsblk, findmnt, findfs, blockdev, blkdiscard, blkzone, isosize, swaplabel |
| Text tools | column, rev, look, col, colcrt, colrm |
| System info | lscpu, lsipc, lsirq, lslocks, lsns, namei, whereis, fincore |
| Processes and limits | prlimit, choom, chcpu |
| Terminal recording | script, scriptlive, scriptreplay |
| Misc | mkfs (wrapper; `mkfs.ext4` from e2fsprogs remains), mcookie, uuidgen, uuidparse, rtcwake, ldattach, ctrlaltdel, uname26 |

`make grow-data` used `sfdisk`; it now uses BusyBox `fdisk` (same result:
partition 2 keeps its start sector and is extended to the end of the card).
The `rtcwake` loss doesn't matter: the RTC can't wake this board anyway.

## e2fsprogs: resize2fs (`BR2_PACKAGE_E2FSPROGS_RESIZE2FS`)

Unused since `make grow-data` recreates the filesystem instead of resizing it
(the stock card's ext4 used features this e2fsprogs can't handle).
`mkfs.ext4` and `e2fsck` are still there.

## Buildroot's S20seedrng (replaced, not lost)

Removed in `rootfs/post-build.sh`; `S25data` now runs `seedrng` with its seed
on `/data`, so the seed survives reboots (it used to live in RAM). This is
what cut about 3 s from boot: D-Bus no longer waits for entropy.

## Restoring

- **All util-linux programs**: add `BR2_PACKAGE_UTIL_LINUX_BINARIES=y` to
  `rootfs/buildroot.config` (about +2.5 MB of initramfs, ~0.1 s of boot).
  Buildroot has no option for single programs from the basic set.
- **A few util-linux programs that have their own option** (not part of the
  set above, never installed): e.g. `BR2_PACKAGE_UTIL_LINUX_WIPEFS`,
  `_PARTX`, `_LSMEM`, `_MORE`, `_RFKILL` (see
  `buildbrain/buildroot/package/util-linux/Config.in`).
- **resize2fs**: `BR2_PACKAGE_E2FSPROGS_RESIZE2FS=y`.
- **socat** (2026-11-10): the Probe terminals use `deck-term` (launcher/)
  instead. Restored 2026-11-20 as a general network tool (Tools > Network).

After *removing* options, Buildroot leaves the old files in its target
directory: delete them there (its `build/packages-file-list.txt` says which
package installed what) and run `make busybox-rebuild`, so BusyBox's own
versions of the same commands are linked again.
