#!/bin/sh
# apk: v2 and v3 packages from a signed local index, installed into a
# private root by the static apk-tools; signatures must verify.
set -eu
B=$(realpath "$1")
I=$B/apk/repo/Packages.adb
R=$B/apkroot-test
fail() { echo "test-apk: FAIL: $*" >&2; exit 1; }

# v2 is three gzip streams; tar sees one archive with all members.
[ "$(gzip -dc "$B/apk/repo/greet-1.0-r0.apk" | tar tf - 2> /dev/null | head -2 | tr '\n' ' ')" = \
	".SIGN.RSA256.book.rsa.pub .PKGINFO " ] || fail "v2 layout"
head -c 4 "$B/apk/repo/greet-1.1-r0.apk" | grep -q '^ADBd$' || fail "v3 magic"

rm -rf "$R"
./apk-root.sh "$R" "$I" verify "$B"/apk/repo/*.apk "$I" > "$B/verify.txt"
[ "$(grep -c ': OK$' "$B/verify.txt")" = 4 ] || fail "signatures"

./apk-root.sh "$R" "$I" add greet=1.0-r0 > /dev/null
[ "$("$R/usr/bin/greet" --version)" = "greet 1.0" ] || fail "v2 install"
grep -qx 'greet=1.0-r0' "$R/etc/apk/world" || fail "world"
./apk-root.sh "$R" "$I" add greet > /dev/null
./apk-root.sh "$R" "$I" upgrade > /dev/null
[ "$("$R/usr/bin/greet" --version)" = "greet 1.1" ] || fail "v3 upgrade"
grep -qx 'P:host-system' "$R/lib/apk/db/installed" || fail "provider"
./apk-root.sh "$R" "$I" del greet > /dev/null
[ ! -e "$R/usr/bin/greet" ] || fail "del"
! grep -q '^P:' "$R/lib/apk/db/installed" || fail "orphan provider kept"

# Without the public key the same index is not trusted.
rm "$R/etc/apk/keys/book.rsa.pub"
! ./apk-root.sh "$R" "$I" verify "$I" > /dev/null 2>&1 || fail "untrusted accepted"
echo "test-apk: OK"
