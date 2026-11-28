#!/bin/sh
# Runs ON THE MAC (`make settime`): print a shell script that sets the Brain's
# clock and RTC to the Mac's current UTC time and stores the Mac's time zone.
# Pipe the output to `ssh brain sh`.
set -e

# POSIX TZ from the Mac's current UTC offset, e.g. -0300 -> "<-03>3",
# +0530 -> "<+0530>-5:30". (Daylight-saving changes need a re-run.)
z=$(date +%z)
sign=$(printf %s "$z" | cut -c1)
hh=$(printf %s "$z" | cut -c2-3)
mm=$(printf %s "$z" | cut -c4-5)
name="<$sign$hh$([ "$mm" = 00 ] || echo "$mm")>"
[ "$sign" = + ] && posix_sign=- || posix_sign=
offset="$posix_sign$((10#$hh))$([ "$mm" = 00 ] || echo ":$mm")"

cat <<EOF
set -e
date -u -s '$(date -u '+%Y-%m-%d %H:%M:%S')' >/dev/null
hwclock -w -u
mkdir -p /data/.deck
echo '$name$offset' > /data/.deck/TZ
echo "Brain clock: \$(TZ='$name$offset' date)   RTC: \$(hwclock -r -u)"
EOF
