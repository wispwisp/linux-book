#!/bin/sh
# test.sh - check that the examples behave as the chapter describes.
# Everything here runs without root; the privileged parts (new
# namespaces, cgroup limits, the container) are only exercised when the
# environment allows them.
set -e
B=${1:-build}
fail() { echo "FAIL: $*" >&2; exit 1; }

# nsinfo: all eight namespace types, and nsfs inode == ls -l number.
out=$($B/nsinfo)
for t in USER NS PID NET UTS IPC CGROUP TIME; do
	echo "$out" | grep -q "CLONE_NEW$t " || fail "nsinfo: CLONE_NEW$t"
done
ino=$(readlink /proc/self/ns/net | tr -dc 0-9)
$B/nsinfo self | grep -q "^net  *$ino " || fail "nsinfo: net inode"

# nsexec: without flags it is a plain fork+exec; with flags it either
# works or is refused with EPERM (no privilege, seccomp, sysctl).
[ "$($B/nsexec -- echo ok)" = ok ] || fail "nsexec plain"
if out=$($B/nsexec -U -u -h inside -- hostname 2>&1); then
	[ "$out" = inside ] || fail "nsexec hostname: $out"
else
	echo "$out" | grep -q 'Operation not permitted' || fail "nsexec: $out"
fi

# cginfo: the process is somewhere in the unified hierarchy.
if grep -q '^0::' /proc/self/cgroup && grep -q ' - cgroup2 ' /proc/self/mountinfo
then
	$B/cginfo | grep -q '^cgroup.controllers' || fail "cginfo"
fi

# Load generators used in the cgroup labs.
$B/memhog 32 16 | tail -1 | grep -q 'touched 32 MiB' || fail "memhog"
$B/spawn 5 | grep -q 'created 5 of 5' || fail "spawn"
$B/spin 0.2 | grep -q '^wall' || fail "spin"

# minicontainer: usage without arguments; a root file system that the
# dynamic loader can actually run from.
$B/minicontainer 2>&1 | grep -q '^usage' || fail "minicontainer usage"
rm -rf $B/rootfs
./mkrootfs.sh $B/rootfs >/dev/null
R=$B/rootfs
L="$R/lib64/ld-linux-x86-64.so.2 --library-path $R/usr/lib/x86_64-linux-gnu"
[ "$($L $R/bin/sh -c 'echo ok')" = ok ] || fail "rootfs sh"
$L $R/bin/grep -q '^root:' $R/etc/passwd || fail "rootfs grep"
rm -rf $B/rootfs
echo "test: OK"
