#!/bin/sh
# RPM: file structure, capabilities, install/upgrade/erase in a private
# database, %config(noreplace), signatures.
set -eu
B=$(realpath "$1")
D=$B/rpmbuild/RPMS
P10=$D/x86_64/greet-1.0-1.x86_64.rpm
P11=$D/x86_64/greet-1.1-1.x86_64.rpm
fail() { echo "test-rpm: FAIL: $*" >&2; exit 1; }

# Our parsers agree with rpm itself.
$B/rpmhdr "$P10" > "$B/hdr.txt"
grep -q '^   1000 NAME .*"greet"$' "$B/hdr.txt" || fail "rpmhdr NAME"
grep -q 'payload at offset .* 28 b5 2f fd$' "$B/hdr.txt" || fail "rpmhdr payload"
[ "$(rpm2cpio "$P10" | $B/cpiols | awk 'NR>1 {print $4}' | tr '\n' ' ')" = \
	"./etc/greet.conf ./usr/bin/greet " ] || fail "cpiols"
rpm -qp --requires "$P10" 2>/dev/null | grep -qx 'libc.so.6(GLIBC_2.34)(64bit)' ||
	fail "elfdeps requirement"

R=$B/rroot-test
rm -rf "$R"
! ./rpm-root.sh "$R" -i "$P10" 2> "$B/deps.txt" || fail "installed without deps"
grep -q 'libc.so.6()(64bit) is needed' "$B/deps.txt" || fail "deps message"
./rpm-root.sh "$R" -i "$D/noarch/host-system-1-1.noarch.rpm" "$P10" > "$B/i.txt"
grep -q 'greet %post: 1' "$B/i.txt" || fail "%post 1"
[ "$("$R/usr/bin/greet" --version)" = "greet 1.0" ] || fail "greet 1.0"

echo Privet > "$R/etc/greet.conf"
./rpm-root.sh "$R" -U "$P11" > "$B/u.txt" 2>&1
[ "$(grep -o 'greet %[a-z]*: [0-9]' "$B/u.txt" | tr '\n' ',')" = \
	"greet %pre: 2,greet %post: 2,greet %preun: 1,greet %postun: 1," ] ||
	fail "scriptlet order: $(cat "$B/u.txt")"
[ "$(cat "$R/etc/greet.conf")" = Privet ] || fail "noreplace"
[ "$(cat "$R/etc/greet.conf.rpmnew")" = "Good day" ] || fail ".rpmnew"
./rpm-root.sh "$R" -V greet | grep -q '^S\.5.*c .*/etc/greet.conf$' || fail "rpm -V"

./rpm-root.sh "$R" -e greet > /dev/null 2>&1
[ ! -e "$R/usr/bin/greet" ] || fail "erase"
[ -e "$R/etc/greet.conf.rpmsave" ] || fail ".rpmsave"
[ "$(./rpm-root.sh "$R" -qa)" = "host-system-1-1.noarch" ] || fail "rpmdb after erase"

# Sign a copy with a fresh key, import the key, verify, then corrupt it.
G=$B/gnupg-rpm
rm -rf "$G"
mkdir -m 700 "$G"
GNUPGHOME=$G gpg -q --batch --passphrase '' \
	--quick-gen-key 'Linux Inside Book RPM <rpm@example.org>' ed25519 sign never
cp "$P10" "$B/signed.rpm"
rpmsign --define "_gpg_path $G" --define "_gpg_name Linux Inside Book RPM" \
	--addsign "$B/signed.rpm" > /dev/null 2>&1
GNUPGHOME=$G gpg --armor --export > "$B/rpm-key.asc"
GNUPGHOME=$G gpgconf --kill gpg-agent
[ "$(stat -c %s "$B/signed.rpm")" = "$(stat -c %s "$P10")" ] || fail "size changed"
./rpm-root.sh "$R" -Kv "$B/signed.rpm" | grep -q 'signature.*NOKEY' || fail "NOKEY"
./rpm-root.sh "$R" --import "$B/rpm-key.asc"
./rpm-root.sh "$R" -K "$B/signed.rpm" | grep -q 'digests signatures OK' || fail "sig OK"
printf 'x' | dd of="$B/signed.rpm" bs=1 seek=8000 conv=notrunc 2> /dev/null
! ./rpm-root.sh "$R" -K "$B/signed.rpm" > /dev/null 2>&1 || fail "corruption not seen"
echo "test-rpm: OK"
