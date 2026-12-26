#!/bin/sh
# Check the life cycle of the hand-made greet .deb in a private root:
# install, conffile kept on upgrade, remove, purge.
set -eu
B=$1
R=$B/root-test
fail() { echo "test-deb: FAIL: $*" >&2; exit 1; }
st() { dpkg-query --admindir="$R/var/lib/dpkg" -W -f='${Version} ${Status}' greet 2>/dev/null || true; }

# The ar parser sees the three members of a .deb in the right order.
$B/arls $B/greet_1.0_amd64.deb | awk 'NR>1 {printf "%s ", $2}' > $B/members.txt
[ "$(cat $B/members.txt)" = "debian-binary control.tar.gz data.tar.gz " ] ||
	fail "members: $(cat $B/members.txt)"
[ "$($B/arls $B/greet_1.0_amd64.deb debian-binary)" = "2.0" ] || fail "debian-binary"

rm -rf "$R"
./dpkg-root.sh "$R" --version > /dev/null
./fake-installed.sh "$R" libc6

./dpkg-root.sh "$R" -i $B/greet_1.0_amd64.deb > $B/install.log
grep -q 'greet.postinst: first installation' $B/install.log || fail "postinst"
[ "$(st)" = "1.0 install ok installed" ] || fail "status after install: $(st)"
[ "$("$R/usr/bin/greet" --version)" = "greet 1.0" ] || fail "greet --version"
[ -d "$R/var/lib/greet" ] || fail "postinst did not see DPKG_ROOT"

# Upgrade with a locally modified conffile: --force-confold keeps it.
echo Privet > "$R/etc/greet.conf"
./dpkg-root.sh "$R" --force-confold -i $B/greet_1.1_amd64.deb > $B/upgrade.log
grep -q 'greet.preinst: upgrade 1.0 1.1' $B/upgrade.log || fail "preinst upgrade"
[ "$(cat "$R/etc/greet.conf")" = "Privet" ] || fail "conffile overwritten"
[ "$(cat "$R/etc/greet.conf.dpkg-dist")" = "Good day" ] || fail "no .dpkg-dist"
[ "$(st)" = "1.1 install ok installed" ] || fail "status after upgrade: $(st)"

./dpkg-root.sh "$R" -r greet > /dev/null
[ ! -e "$R/usr/bin/greet" ] || fail "program not removed"
[ -e "$R/etc/greet.conf" ] || fail "conffile removed by -r"
[ "$(st)" = "1.1 deinstall ok config-files" ] || fail "status after remove: $(st)"

./dpkg-root.sh "$R" -P greet > /dev/null
[ ! -e "$R/etc/greet.conf" ] || fail "conffile not purged"
[ ! -e "$R/var/lib/greet" ] || fail "postrm purge"
[ -z "$(st)" ] || fail "status after purge: $(st)"
echo "test-deb: OK"
