#!/bin/sh
# apt on a private root: install, solver decisions, signed repository and
# a tampered index. Everything is local (file: URIs), no network.
set -eu
B=$(realpath "$1")
fail() { echo "test-apt: FAIL: $*" >&2; exit 1; }
st() { dpkg-query --admindir="$B/aroot/var/lib/dpkg" -W -f='${Version}' "$1"; }

./mkrepo.sh "$B/repo"
A="./apt-root.sh $B/aroot $B/repo"
rm -rf "$B/aroot"
$A apt-get -q update > /dev/null
$A apt-get -q install -y libgreet=1.0-1 oldtool=1.0-1 > /dev/null
[ "$(st oldtool)" = 1.0-1 ] || fail "oldtool 1.0 not installed"

# Breaks: oldtool (<< 2.0) forces the upgrade of oldtool; first alternative
# of "nginx-light | httpd" wins; Recommends are installed.
$A apt-get -s install webapp > "$B/sim.txt" 2>&1
for p in "oldtool \[1.0-1\] (2.0-1" "libgreet \[1.0-1\] (2.0-1" "nginx-light" "webapp-doc"; do
	grep -q "^Inst $p" "$B/sim.txt" || fail "simulation: $p"
done
! grep -q '^Inst webapp-extras' "$B/sim.txt" || fail "Suggests installed"

# A held oldtool makes the request impossible.
$A apt-mark hold oldtool > /dev/null
! $A apt-get -s install webapp > "$B/held.txt" 2>&1 || fail "held: solved"
grep -q 'conflicting assignments' "$B/held.txt" || fail "held: message"
$A apt-mark unhold oldtool > /dev/null

$A apt-get -q install -y webapp > /dev/null 2>&1
[ "$(st webapp)" = 3.0-1 ] && [ "$(st oldtool)" = 2.0-1 ] || fail "install webapp"
$A apt-get -q install -y lighttpd > /dev/null 2>&1
[ -z "$(st nginx-light 2>/dev/null)" ] || fail "nginx-light not removed"

# Signed repository: a good InRelease is accepted, a modified index is not.
G=$B/gnupg
rm -rf "$G" "$B/sroot" "$B/srepo"
mkdir -m 700 "$G"
GNUPGHOME=$G gpg -q --batch --passphrase '' \
	--quick-gen-key 'Linux Inside Book Repo <repo@example.org>' ed25519 sign never
./mkrepo.sh "$B/srepo" "$G"
GNUPGHOME=$G gpgconf --kill gpg-agent
S="./apt-root.sh $B/sroot $B/srepo"
$S apt-get -q update > "$B/sup.txt" 2>&1 || fail "signed update"
! grep -q '^[WE]:' "$B/sup.txt" || fail "signed update warnings"
sed -i 's/new ABI/new ABI, trust me/' "$B/srepo/Packages"
gzip -9nkf "$B/srepo/Packages"
rm -rf "$B/sroot"
! $S apt-get -q update > "$B/bad.txt" 2>&1 || fail "tampered index accepted"
grep -q 'Hash Sum mismatch' "$B/bad.txt" || fail "no hash mismatch"
echo "test-apt: OK"
