#!/bin/sh
# Build a local "flat" apt repository from repo/packages.txt:
#   OUT/pool/*.deb, OUT/Packages(.gz), OUT/Release, and with a key also
#   OUT/InRelease (clear-signed Release) and OUT/key.asc (public key).
# Usage: ./mkrepo.sh OUT [GNUPGHOME]
set -eu
here=$(dirname "$(realpath "$0")")
O=$(realpath -m "$1")
rm -rf "$O"
mkdir -p "$O/pool" "$O/stanzas"

# One file per stanza (blank lines separate stanzas, '#' lines are comments).
grep -v '^#' "$here/repo/packages.txt" |
	awk -v dir="$O/stanzas" 'BEGIN { RS = "" } { print > (dir "/" NR) }'

for s in "$O"/stanzas/*; do
	p=$(sed -n 's/^Package: //p' "$s")
	v=$(sed -n 's/^Version: //p' "$s")
	d=$O/stage/${p}_$v
	mkdir -p "$d/DEBIAN" "$d/usr/share/$p"
	{
		cat "$s"
		echo "Architecture: all"
		echo "Maintainer: Linux Inside Book <book@example.org>"
	} > "$d/DEBIAN/control"
	echo "$v" > "$d/usr/share/$p/VERSION"
	dpkg-deb --root-owner-group -Zgzip --build "$d" "$O/pool/${p}_${v}_all.deb" > /dev/null
done
rm -rf "$O/stage" "$O/stanzas"

# The index: control fields of every package plus Filename, Size, hashes.
(cd "$O" && dpkg-scanpackages --multiversion pool > Packages 2> /dev/null)
gzip -9nk "$O/Packages"

# Release lists the hashes of the index files; it is what gets signed.
{
	echo "Origin: Linux Inside Book"
	echo "Label: book"
	echo "Suite: local"
	echo "Date: $(LC_ALL=C date -u -R)"
	echo "SHA256:"
	for f in Packages Packages.gz; do
		printf ' %s %s %s\n' "$(sha256sum < "$O/$f" | cut -d' ' -f1)" \
			"$(stat -c %s "$O/$f")" "$f"
	done
} > "$O/Release"

if [ $# -ge 2 ]; then
	export GNUPGHOME="$2"
	gpg --batch --yes --armor --export > "$O/key.asc"
	gpg --batch --yes --clearsign -o "$O/InRelease" "$O/Release"
fi
