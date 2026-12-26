#!/bin/sh
# Pretend that host packages (e.g. libc6) are installed in a private dpkg
# root: copy their status stanzas from the host database, with no files.
# Usage: ./fake-installed.sh ROOT PACKAGE...
set -eu
R=$1
shift
for p in "$@"; do
	dpkg-query -s "$p" >> "$R/var/lib/dpkg/status"
	echo >> "$R/var/lib/dpkg/status"
	# dpkg expects a file list for every installed package
	: > "$R/var/lib/dpkg/info/$(dpkg-query -W -f='${binary:Package}' "$p").list"
done
