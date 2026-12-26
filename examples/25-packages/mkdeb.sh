#!/bin/sh
# Build greet_<version>_amd64.deb by hand: compile, install into a staging
# tree with DESTDIR, add DEBIAN/ with control data, then call dpkg-deb.
# Usage: ./mkdeb.sh VERSION BUILD_DIR
set -eu
V=$1
B=$(realpath -m "$2")
here=$(dirname "$(realpath "$0")")
src=$B/src/greet-$V
stage=$B/deb/greet_$V

rm -rf "$src" "$stage"
mkdir -p "$B/src" "$stage/DEBIAN"
cp -r "$here/greet" "$src"
# A new upstream version may ship a different default configuration.
if [ -f "$here/deb/greet.conf-$V" ]; then
	cp "$here/deb/greet.conf-$V" "$src/greet.conf"
fi
make -s -C "$src" VERSION="$V"
make -s -C "$src" install DESTDIR="$stage"

# Installed-Size is in KiB, as dpkg-gencontrol would compute it.
size=$(du -k -s --exclude=DEBIAN "$stage" | cut -f1)
sed -e "s/@VERSION@/$V/" -e "s/@SIZE@/$size/" "$here/deb/control.in" \
	> "$stage/DEBIAN/control"
cp "$here/deb/conffiles" "$stage/DEBIAN/"
for s in preinst postinst prerm postrm; do
	install -m 0755 "$here/deb/$s" "$stage/DEBIAN/$s"
done
# md5sums lists regular files; conffile hashes go to the status database.
(cd "$stage" && find usr -type f -exec md5sum {} + | sort -k2) \
	> "$stage/DEBIAN/md5sums"

# --root-owner-group: store root:root in tar headers without being root.
# -Zgzip: gzip instead of the default zstd, so plain tar can read it.
dpkg-deb --root-owner-group -Zgzip --build "$stage" "$B/greet_${V}_amd64.deb"
