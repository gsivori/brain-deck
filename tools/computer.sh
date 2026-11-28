#!/bin/sh
# Runs on the Mac: print "<name> <address>" of this Mac on its local network,
# for the Brain's "computer" over Wi-Fi (/data/.deck/computer, read by
# /etc/udhcpc-wlan0.sh there). The address is the one on the interface of the
# default route (Wi-Fi or the dock's Ethernet: both are on the LAN).
if=$(route -n get default 2>/dev/null | awk '/interface:/ { print $2 }')
addr=$(ipconfig getifaddr "$if" 2>/dev/null)
echo "$(scutil --get LocalHostName) ${addr:-}"
