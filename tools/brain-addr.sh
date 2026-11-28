#!/bin/sh
# Runs on the Mac: print the Brain's address, the first that answers SSH:
# 1. the USB link: normally 10.42.0.1, reached directly over the USB Ethernet
#    interface. With Internet Sharing to that interface, macOS bridges it and
#    the Mac no longer has a 10.42.0.x address; the Brain then answers at the
#    address Internet Sharing's DHCP server leased to its fixed MAC
#    (02:42:de:c0:00:01).
# 2. Wi-Fi: the name "brain-deck", which the Brain gives the router with its
#    DHCP request (most home routers put it in their DNS), or $BRAIN_WIFI.
# Nothing answering: 10.42.0.1, so the error names the usual address.
answers() { nc -z -G 2 "$1" 22 >/dev/null 2>&1; }

usb=10.42.0.1
if route -n get 10.42.0.1 2>/dev/null | /usr/bin/grep -q 'gateway'; then
	# No direct route: look up the lease (bootpd writes MACs without zero padding).
	ip=$(awk '/ip_address=/ { sub(/.*=/, ""); ip = $0 }
	          /hw_address=1,2:42:de:c0:0:1$/ { print ip }' /var/db/dhcpd_leases 2>/dev/null | tail -1)
	[ -n "$ip" ] && usb=$ip
fi
for a in "$usb" ${BRAIN_WIFI:-} brain-deck; do
	answers "$a" && { echo "$a"; exit 0; }
done
echo 10.42.0.1
