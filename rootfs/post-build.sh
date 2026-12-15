#!/bin/sh
# Runs after buildbrain's post-build.sh, which (re)writes /etc/securetty.
set -e
TARGET_DIR="$1"

# Allow root login on the USB serial gadget.
grep -qx ttyGS0 "${TARGET_DIR}/etc/securetty" || echo ttyGS0 >> "${TARGET_DIR}/etc/securetty"

# The rootfs is RAM; keep SSH state on the SD card (directories made by S25data)
# so the host key is stable across boots and authorized_keys can be added.
rm -rf "${TARGET_DIR}/etc/dropbear" "${TARGET_DIR}/root/.ssh"
ln -s /data/.deck/dropbear "${TARGET_DIR}/etc/dropbear"
ln -s /data/.deck/ssh "${TARGET_DIR}/root/.ssh"

# Bluetooth pairings (link keys) likewise, so keyboards reconnect after boot.
rm -rf "${TARGET_DIR}/var/lib/bluetooth"
mkdir -p "${TARGET_DIR}/var/lib"
ln -s /data/.deck/bluetooth "${TARGET_DIR}/var/lib/bluetooth"

# Web browser (bookmarks, history) and IRC (servers, nick) settings, too.
for d in links irssi; do
	rm -rf "${TARGET_DIR}/root/.$d"
	ln -s "/data/.deck/$d" "${TARGET_DIR}/root/.$d"
done

# Kernel modules (Wi-Fi) are built after the initramfs, so `make deploy` puts
# them on the SD card: /lib/modules/<version> for modprobe.
rm -rf "${TARGET_DIR}/lib/modules"
ln -s /data/.deck/kmod "${TARGET_DIR}/lib/modules"

# The RNG seed is handled by S25data on /data instead (see there).
rm -f "${TARGET_DIR}/etc/init.d/S20seedrng"

# A floor for the clock: the Brain's clock can never be earlier than the
# image that runs on it (S60clock fixes it from the computer when it is).
date -u +%s > "${TARGET_DIR}/etc/deck-build-epoch"

# Extras that live on the SD card, not in the RAM rootfs: flite (`say`), the
# network/hardware tools (Tools > Network) and deck-dm (Tools > Game master). The files go to
# images/extras/{bin,lib,data}; `make deploy` copies them to
# /data/.deck/extras. In RAM each program is replaced by a small wrapper (so
# menus, shell and SSH find it at its usual path) and each data directory by
# a symlink. Saves RAM and keeps the image under control (see uEnv.txt).
# Buildroot installs a package into the target once, so later builds find a
# wrapper, not a program: files already in images/extras are then kept.
# ($BINARIES_DIR is set by Buildroot.)
EXTRAS="${BINARIES_DIR}/extras"
X=/data/.deck/extras
EXTRA_PROGS="usr/bin/flite usr/bin/flite_cmu_us_kal16 usr/bin/tcpdump
	usr/bin/socat usr/bin/arp-scan usr/sbin/mtr usr/sbin/mtr-packet
	usr/bin/iperf3 usr/bin/picocom usr/sbin/flashrom usr/bin/deck-dm"
EXTRA_LIBS="libflite libpcap libiperf"
EXTRA_DATA="usr/share/arp-scan etc/arp-scan"
mkdir -p "$EXTRAS/bin" "$EXTRAS/lib" "$EXTRAS/data"
for f in $EXTRA_PROGS; do
	t="${TARGET_DIR}/$f"
	n=${f##*/}
	[ -f "$t" ] || continue
	if [ "$(head -c 4 "$t")" = "$(printf '\177ELF')" ]; then
		mv -f "$t" "$EXTRAS/bin/$n"
		# Everything runs as root; a setuid bit (arp-scan, mtr-packet) would
		# only make the loader ignore LD_LIBRARY_PATH.
		chmod u-s,g-s "$EXTRAS/bin/$n"
		cat > "$t" <<WRAPPER
#!/bin/sh
# $n lives on the SD card in $X (copied by \`make deploy\`).
[ -x $X/bin/$n ] || { echo "$n: not installed in $X" >&2; exit 127; }
export LD_LIBRARY_PATH=$X/lib\${LD_LIBRARY_PATH:+:\$LD_LIBRARY_PATH}
exec $X/bin/$n "\$@"
WRAPPER
		chmod 755 "$t"
	fi
done
for l in $EXTRA_LIBS; do
	for t in "${TARGET_DIR}"/usr/lib/$l*; do
		[ -e "$t" ] || [ -L "$t" ] || continue
		rm -f "$EXTRAS/lib/${t##*/}"
		mv "$t" "$EXTRAS/lib/"
	done
done
for d in $EXTRA_DATA; do
	t="${TARGET_DIR}/$d"
	if [ -d "$t" ] && [ ! -L "$t" ]; then
		rm -rf "$EXTRAS/data/$d"
		mkdir -p "$(dirname "$EXTRAS/data/$d")"
		mv "$t" "$EXTRAS/data/$d"
	fi
	if [ -d "$EXTRAS/data/$d" ]; then
		ln -sfn "$X/data/$d" "$t"
	fi
done

# zsh (interactive shell, see profile.d/deck-shell.sh): its function library
# is 7.8 MB of RAM as installed, mostly completions for commands this system
# doesn't have. Keep the completion system (Base, Zsh), completions for
# commands that exist here (Unix, Linux) plus their helpers, and the line
# editor widgets and utilities (Zle, Misc). ($BUILD_DIR is set by Buildroot.)
ZFN="${TARGET_DIR}/usr/share/zsh/5.9/functions"
ZSRC="${BUILD_DIR}/zsh-5.9"
if [ -d "$ZFN" ] && [ -d "$ZSRC" ]; then
	keep=$(mktemp)
	ls "$ZSRC/Completion" | grep -v / >> "$keep"     # compinit, compdump, ...
	for f in "$ZSRC"/Completion/Base/*/* "$ZSRC"/Completion/Zsh/*/* \
		 "$ZSRC"/Functions/Zle/* "$ZSRC"/Functions/Misc/*; do
		echo "${f##*/}" >> "$keep"
	done
	for f in "$ZSRC"/Completion/Unix/*/* "$ZSRC"/Completion/Linux/*/*; do
		line=$(head -n 1 "$f")
		case "$line" in
		'#compdef '*) ;;
		*) echo "${f##*/}" >> "$keep"; continue ;;    # a helper
		esac
		for w in ${line#\#compdef }; do
			case "$w" in
			-*-) ;;                                  # a context: keep
			-*|*[!A-Za-z0-9._+-]*) continue ;;      # an option or pattern
			*) [ -e "${TARGET_DIR}/bin/$w" ] || [ -e "${TARGET_DIR}/sbin/$w" ] ||
			   [ -e "${TARGET_DIR}/usr/bin/$w" ] || [ -e "${TARGET_DIR}/usr/sbin/$w" ] ||
			   continue ;;
			esac
			echo "${f##*/}" >> "$keep"
			break
		done
	done
	for f in "$ZFN"/*; do
		grep -qxF "${f##*/}" "$keep" || rm -f "$f"
	done
	rm -f "$keep"
	# run-help pages, the new-user wizard, and modules nothing here uses
	rm -rf "${TARGET_DIR}/usr/share/zsh/5.9/help" "${TARGET_DIR}/usr/share/zsh/5.9/scripts"
	for m in example zftp newuser; do
		rm -f "${TARGET_DIR}/usr/lib/zsh/5.9/zsh/$m.so"
	done
fi
