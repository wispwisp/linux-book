#!/bin/sh
# Build a local Alpine repository with the static apk-tools:
#   greet 1.0-r0 in the v2 format (by hand, mkapk2.py),
#   greet 1.1-r0 and host-system in the v3 format (apk mkpkg),
#   a signed index Packages.adb (apk mkndx). Usage: apk/mkapk.sh BUILD_DIR
set -eu
here=$(dirname "$(realpath "$0")")
top=$(dirname "$here")
APK=$(realpath "$top/../../.cache/tools/apk.static")
B=$(realpath -m "$1")
O=$B/apk
rm -rf "$O"
mkdir -p "$O/repo" "$O/empty"

# An RSA key pair: Alpine signs packages and indexes with plain RSA keys;
# the file name of the public key is the key's name.
openssl genrsa -out "$O/book.rsa" 2048 2> /dev/null
openssl rsa -in "$O/book.rsa" -pubout -out "$O/book.rsa.pub" 2> /dev/null

for v in 1.0 1.1; do
	mkdir -p "$O/src-$v"
	cp "$top/greet/greet.c" "$top/greet/greet.conf" "$top/greet/Makefile" "$O/src-$v/"
	if [ -f "$top/deb/greet.conf-$v" ]; then
		cp "$top/deb/greet.conf-$v" "$O/src-$v/greet.conf"
	fi
	make -s -C "$O/src-$v" VERSION=$v
	make -s -C "$O/src-$v" install DESTDIR="$O/stage-$v"
done

# v2: three gzip streams, signed with the same key
python3 -I "$here/mkapk2.py" greet 1.0-r0 "$O/stage-1.0" \
	"$O/repo/greet-1.0-r0.apk" "$O/book.rsa" book.rsa

# v3: apk mkpkg writes an ADB container (metadata, signature, data)
"$APK" mkpkg --sign-key "$O/book.rsa" \
	--info name:greet --info version:1.1-r0 --info arch:x86_64 \
	--info description:"greeting program, apk v3 format" \
	--info license:MIT --info origin:greet --info depends:so:libc.so.6 \
	--script post-upgrade:"$here/post-upgrade" \
	--files "$O/stage-1.1" --output "$O/repo/greet-1.1-r0.apk"

# A package without files that provides what the host already has.
"$APK" mkpkg --sign-key "$O/book.rsa" \
	--info name:host-system --info version:1-r0 --info arch:noarch \
	--info description:"capabilities of the host" --info license:MIT \
	--info provides:so:libc.so.6=6 \
	--files "$O/empty" --output "$O/repo/host-system-1-r0.apk"

"$APK" --keys-dir "$O" mkndx --sign-key "$O/book.rsa" \
	--output "$O/repo/Packages.adb" "$O"/repo/*.apk
