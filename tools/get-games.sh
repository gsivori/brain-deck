#!/bin/sh
# Runs on the Mac: download every game in tools/games.list into games/
# (skipping ones already there). `make games` then copies games/ to the Brain.
set -e
mkdir -p games
grep -v '^#' tools/games.list | grep . | while read -r line; do
	url=${line##* }
	name=$(printf '%s' "${line% *}" | sed 's/[[:space:]]*$//')
	[ -s "games/$name" ] && continue
	echo "downloading $name"
	curl -fsSL --max-time 120 -o "games/$name.part" "$url"
	mv "games/$name.part" "games/$name"
done
