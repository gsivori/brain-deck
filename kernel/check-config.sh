#!/bin/sh
# Fail if any setting in the fragment ($1) did not survive into .config ($2),
# e.g. because a dependency forced it back. merge_config only warns.
fail=0
while IFS= read -r line; do
	case "$line" in
		CONFIG_*=*) want="$line" ;;
		"# CONFIG_"*" is not set") want="$line" ;;
		*) continue ;;
	esac
	sym=$(echo "$want" | sed -E 's/^# (CONFIG_[A-Za-z0-9_]+) is not set$/\1/; s/=.*//')
	if [ "${want#\#}" != "$want" ]; then
		# Disabled: absent or "not set" both count.
		grep -q "^$sym=" "$2" && { echo "config: $sym still enabled"; fail=1; }
	else
		grep -qxF "$want" "$2" || { echo "config: wanted $want, got: $(grep "^$sym=\|# $sym is not set" "$2")"; fail=1; }
	fi
done < "$1"
[ $fail = 0 ] && echo "config: fragment applied"
exit $fail
