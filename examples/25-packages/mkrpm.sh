#!/bin/sh
# Build greet as source and binary RPMs with rpmbuild in a private topdir.
# Usage: ./mkrpm.sh VERSION BUILD_DIR
set -eu
V=$1
B=$(realpath -m "$2")
here=$(dirname "$(realpath "$0")")
T=$B/rpmbuild
mkdir -p "$T/SOURCES" "$T/SPECS"

# Upstream tarball, the same files as greet_1.0.orig.tar.gz for Debian;
# version 1.1 ships another default greet.conf, as in mkdeb.sh.
s=$B/rpmsrc/greet-$V
rm -rf "$s"
mkdir -p "$s"
cp "$here/greet/greet.c" "$here/greet/greet.conf" "$here/greet/Makefile" "$s/"
if [ -f "$here/deb/greet.conf-$V" ]; then
	cp "$here/deb/greet.conf-$V" "$s/greet.conf"
fi
tar -C "$B/rpmsrc" --sort=name --owner=0 --group=0 --mtime=@1798192800 \
	-czf "$T/SOURCES/greet-$V.tar.gz" "greet-$V"
cp "$here/rpm/greet.spec" "$here/rpm/host-system.spec" "$T/SPECS/"
# rpmbuild checks BuildRequires against an rpm database: use an empty one.
[ -d "$T/rpmdb" ] || rpmdb --dbpath "$T/rpmdb" --initdb

# _topdir: all rpmbuild directories (BUILD, RPMS, SRPMS...) below $T.
# The changelog date becomes the timestamp of every file in the package.
# debug_package %{nil}: no -debuginfo subpackage (its helper needs cpio).
rpmbuild --define "_topdir $T" --define "_dbpath $T/rpmdb" \
	--define "debug_package %{nil}" \
	--define "source_date_epoch_from_changelog 1" \
	--define "build_mtime_policy clamp_to_source_date_epoch" \
	--define "ver $V" -ba "$T/SPECS/greet.spec"
[ -e "$T/RPMS/noarch/host-system-1-1.noarch.rpm" ] ||
	rpmbuild --define "_topdir $T" --define "_dbpath $T/rpmdb" \
		-bb "$T/SPECS/host-system.spec"
