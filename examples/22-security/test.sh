#!/bin/sh
# test.sh - check that the examples behave as the chapter describes.
set -e
B=${1:-build}
fail() { echo "FAIL: $*" >&2; exit 1; }

$B/ids | grep -q '^no_new_privs:    0' || fail "ids: no_new_privs"
$B/dac $B >/dev/null || fail "dac"
$B/caps decode a80425fb | grep -q 'chown,dac_override,fowner' || fail "caps decode"
# Some operations would succeed for root; only check as a non-root user.
if [ "$(id -u)" != 0 ]; then
	$B/caps try $B >/dev/null || fail "caps try"
fi

# seccomp: uname is denied, AF_UNIX allowed, filters stack, nnp required.
! $B/seccomp_run uname >/dev/null 2>&1 || fail "seccomp_run uname"
$B/seccomp_run sh -c 'grep -q "^NoNewPrivs:.1" /proc/self/status' || fail "nnp"
if [ "$(id -u)" != 0 ]; then
	$B/seccomp_run --no-nnp true 2>&1 | grep -q 'Permission denied' \
		|| fail "seccomp without nnp"
fi
out=$($B/seccomp_actions)
echo "$out" | grep -q 'errno = 4095' || fail "MAX_ERRNO cap"
echo "$out" | grep -q 'si_errno=42' || fail "TRAP data"
echo "$out" | grep -q 'killed by signal 31' || fail "KILL_PROCESS"
out=$($B/seccomp_notify $B)
echo "$out" | grep -q 'mkdir(denied) = -1 (Read-only file system)' || fail "notify"
echo "$out" | grep -q 'mkdir(faked) = 0 (ok); exists: no' || fail "notify fake"

# Landlock: skip if the kernel or a seccomp profile does not offer it.
if $B/landlock_run -r / -- true 2>/dev/null; then
	$B/landlock_run -r /usr -r /etc -- cat /etc/hostname >/dev/null \
		|| fail "landlock allowed read"
	! $B/landlock_run -r /usr -r /etc -- ls / >/dev/null 2>&1 \
		|| fail "landlock denied read"
fi
echo "test: OK"
