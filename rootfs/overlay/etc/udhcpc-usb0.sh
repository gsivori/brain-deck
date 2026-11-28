#!/bin/sh
# udhcpc script for usb0. Internet Sharing on the computer (macOS) answers
# DHCP with an address, a router and DNS: add that address *next to* the fixed
# 10.42.0.1 (which keeps working without sharing), route the internet through
# it, and sync the clock. Without sharing nobody answers and nothing changes.
STATE=/tmp/udhcpc-usb0.addr            # address we added, to remove it later

drop() {
	[ -s "$STATE" ] && ip addr del "$(cat "$STATE")" dev "$interface" 2>/dev/null
	rm -f "$STATE"
	ip route del default dev "$interface" 2>/dev/null
	: > /etc/resolv.conf
	sed -i '/ computer$/d' /etc/hosts
	echo "10.42.0.2 computer" >> /etc/hosts
}

case "$1" in
deconfig)
	drop
	;;
bound|renew)
	new="$ip/${mask:-24}"
	if [ "$(cat "$STATE" 2>/dev/null)" != "$new" ]; then
		drop
		ip addr add "$new" dev "$interface"
		echo "$new" > "$STATE"
	fi
	ip route replace default via "${router%% *}" dev "$interface"
	: > /etc/resolv.conf
	for d in $dns; do echo "nameserver $d" >> /etc/resolv.conf; done
	# "computer" = the machine on the cable (deck-remote's default host)
	sed -i '/ computer$/d' /etc/hosts
	echo "${router%% *} computer" >> /etc/hosts
	# Clock from the internet (the RTC can lose time); then keep the RTC in step.
	(ntpd -n -q -p pool.ntp.org && hwclock -w -u) >/dev/null 2>&1 &
	;;
esac
exit 0
