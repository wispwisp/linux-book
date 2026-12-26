#!/bin/sh
# Build greet from source with dpkg-buildpackage, as a distribution would:
# upstream tarball (orig.tar) + debian/ directory -> source and binary
# packages. Usage: ./mkdsc.sh BUILD_DIR
set -eu
B=$(realpath -m "$1")
here=$(dirname "$(realpath "$0")")
w=$B/dsc
rm -rf "$w"
mkdir -p "$w"

# The upstream release tarball: greet-1.0/ with the upstream files only.
tar -C "$here" --transform 's|^greet|greet-1.0|' --exclude=greet/greet \
	--sort=name --owner=0 --group=0 --mtime=@1798192800 \
	-czf "$w/greet_1.0.orig.tar.gz" greet
tar -C "$w" -xzf "$w/greet_1.0.orig.tar.gz"
cp -r "$here/debian" "$w/greet-1.0/"

# -us -uc: do not sign .dsc and .changes (no OpenPGP key here).
cd "$w/greet-1.0"
dpkg-buildpackage -us -uc
