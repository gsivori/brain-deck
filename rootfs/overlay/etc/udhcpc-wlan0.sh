#!/bin/sh
# udhcpc script for wlan0 (deck-wifi): address, default route and DNS from
# the Wi-Fi network, then the clock from the internet.
#
# "computer" (deck-remote's default host, /etc/hosts) then becomes the Mac on
# this network, unless the USB cable is the link: `make deploy` and `make
# settime` leave "<name> <address>" of the Mac in /data/.deck/computer. The
# name is looked up first (most home routers know their DHCP
# clients' names), so a new address for the Mac is found too.
COMPUTER=/data/.deck/computer

set_computer() {
	[ -s "$COMPUTER" ] || return
	[ "$(cat /sys/class/net/usb0/carrier 2>/dev/null)" = 1 ] && return
	read -r name addr < "$COMPUTER"
	found=$(nslookup "$name" 2>/dev/null |
		awk '/^Name:/ { n = 1 } n && /^Address:? *[0-9]+\.[0-9]+\.[0-9]+\.[0-9]+$/ { print $NF; exit }')
	addr=${found:-$addr}
	[ -n "$addr" ] || return
	sed -i '/ computer$/d' /etc/hosts
	echo "$addr computer" >> /etc/hosts
}

case "$1" in
deconfig)
	ip addr flush dev "$interface"
	;;
bound|renew)
	ip addr flush dev "$interface"
	ip addr add "$ip/${mask:-24}" dev "$interface"
	[ -n "$router" ] && ip route replace default via "${router%% *}" dev "$interface"
	: > /etc/resolv.conf
	for d in $dns; do echo "nameserver $d" >> /etc/resolv.conf; done
	set_computer
	(ntpd -n -q -p pool.ntp.org && hwclock -w -u) >/dev/null 2>&1 &
	;;
esac
exit 0
