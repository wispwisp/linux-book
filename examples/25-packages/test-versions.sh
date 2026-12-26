#!/bin/sh
# vercmp must order every pair from versions.txt exactly as dpkg does.
set -eu
B=$1
grep -v '^#' versions.txt | while read -r a b; do
	if dpkg --compare-versions "$a" lt "$b"; then d='<'
	elif dpkg --compare-versions "$a" eq "$b"; then d='='
	else d='>'
	fi
	r=$($B/vercmp "$a" "$b")
	[ "$r" = "$a $d $b" ] || { echo "test-versions: FAIL: $r, dpkg: $d" >&2; exit 1; }
done
echo "test-versions: OK"
