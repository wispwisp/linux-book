#!/bin/sh
# Check the kernel-side behaviour described in the chapter: in-place
# rewrite of a mapped file is visible (and truncation gives SIGBUS), while
# rename(2) keeps the old inode for running processes.
set -eu
B=$1
fail() { echo "test-replace: FAIL: $*" >&2; exit 1; }

$B/truncmap inplace $B/lib.bin > $B/inplace.txt
grep -q "page 0: 'B'" $B/inplace.txt || fail "in-place: page 0"
grep -q "page 2: SIGBUS" $B/inplace.txt || fail "in-place: page 2"
$B/truncmap rename $B/lib.bin > $B/rename.txt
[ "$(grep -c "'A'" $B/rename.txt)" = 4 ] || fail "rename: old mapping changed"

./live-upgrade.sh $B > $B/live.txt
grep -q '^running: Hello, world! (greet 1.0)$' $B/live.txt || fail "live: old"
grep -q '^new:     Good day, world! (greet 1.1)$' $B/live.txt || fail "live: new"
grep -q '^/proc/PID/exe -> /usr/bin/greet (deleted)$' $B/live.txt || fail "live: exe"
grep -q '^find-deleted: greet /usr/bin/greet$' $B/live.txt || fail "find-deleted"

# The dpkg-buildpackage result: computed dependency and automatic conffile.
d=$B/dsc/greet_1.0-1_amd64.deb
[ "$(dpkg-deb -f $d Depends)" = "libc6 (>= 2.34)" ] || fail "shlibs:Depends"
dpkg-deb --ctrl-tarfile $d | tar -xOf - ./conffiles | grep -qx /etc/greet.conf ||
	fail "conffiles"
echo "test-replace: OK"
