#!/bin/sh
# mkrootfs.sh - build a tiny root file system from host binaries.
#
# Copies a few programs and the shared libraries they need (as listed
# by ldd) into DIR, keeping the library paths, so that a process with
# DIR as its root can run them. No root privileges are needed.
#
# Usage: mkrootfs.sh DIR
set -e
DIR=${1:?usage: mkrootfs.sh DIR}
PROGS="sh ls cat ps id hostname mount umount sleep grep head ip"

mkdir -p "$DIR"
for d in bin proc sys dev tmp etc root; do
	mkdir -p "$DIR/$d"
done
chmod 1777 "$DIR/tmp"

for p in $PROGS; do
	path=$(command -v "$p") || { echo "mkrootfs: $p not found" >&2; exit 1; }
	# Resolve symlinks such as /bin/sh -> dash.
	cp -L "$path" "$DIR/bin/$p"
	# Copy every library ldd reports, at the same absolute path.
	for lib in $(ldd "$path" | grep -o '/[^ ]*'); do
		mkdir -p "$DIR$(dirname "$lib")"
		cp -L "$lib" "$DIR$lib"
	done
done

echo "root:x:0:0:root:/root:/bin/sh" > "$DIR/etc/passwd"
echo "root:x:0:" > "$DIR/etc/group"
echo "mkrootfs: $(find "$DIR" -type f | wc -l) files in $DIR"
