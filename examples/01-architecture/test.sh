#!/bin/sh
# Run the chapter 01 examples and check that they behave as the text says.
set -eu
B=build
fail() { echo "FAIL: $*" >&2; exit 1; }

# user code runs with CPL 3; privileged instructions and kernel addresses kill it
out=$($B/rings)
echo "$out" | grep -q '^CPL (low two bits of cs) = 3$' || fail "rings: CPL"
echo "$out" | grep -q '^cs = 0x0033' || fail "rings: cs"
[ "$(echo "$out" | grep -c 'killed by SIGSEGV')" -eq 5 ] || fail "rings: SIGSEGV"
echo "$out" | grep -q 'sidt: base 0xffffffffffff0000 limit 0' || fail "rings: UMIP emulation"

# each CPU exception becomes its own signal; first touch of a page is a page fault
out=$($B/exceptions)
echo "$out" | grep -q '^  FPE .*si_code=1 ' || fail "exceptions: #DE"
echo "$out" | grep -q '^  TRAP ' || fail "exceptions: #BP"
echo "$out" | grep -q '^  ILL .*si_code=2 ' || fail "exceptions: #UD"
echo "$out" | grep -q '^  SEGV .*si_code=128 ' || fail "exceptions: #GP"
echo "$out" | grep -q '^  SEGV .*si_code=1 si_addr=0x10$' || fail "exceptions: #PF"
echo "$out" | grep -Eq '^touched 4096 pages: 40[0-9][0-9] page faults first time, [0-9] second' \
	|| fail "exceptions: minor faults"

# user loop is charged as user time, read() of /dev/zero as system time
out=$($B/ustime)
echo "$out" | grep -Eq '^loop in user space +user 0\.[3-6][0-9] s' || fail "ustime: user"
echo "$out" | grep -Eq '^read\(\) /dev/zero +user 0\.0[0-9] s  sys 0\.[3-6][0-9] s' || fail "ustime: sys"
echo "$out" | grep -Eq '^usleep\(\) x 20 .*voluntary cs (19|2[0-9])$' || fail "ustime: cs"

# ioctl: FIONREAD on a pipe, MTU of lo, ENOTTY for a request the driver does not know
out=$($B/ioctl_demo)
echo "$out" | grep -q '^FIONREAD on a pipe: 5 bytes$' || fail "ioctl_demo: FIONREAD"
echo "$out" | grep -q '^SIOCGIFMTU lo: mtu ' || fail "ioctl_demo: SIOCGIFMTU"
echo "$out" | grep -q 'Inappropriate ioctl for device' || fail "ioctl_demo: ENOTTY"
echo "$out" | grep -q '^BLKGETSIZE64    = 0x80081272: dir=read ' || fail "ioctl_demo: decode"

# netlink: the same interface list as /sys/class/net
nl=$($B/nl_links | awk '{print $2}' | sort | tr '\n' ' ')
sys=$(ls /sys/class/net | sort | tr '\n' ' ')
[ "$nl" = "$sys" ] || fail "nl_links: '$nl' != '$sys'"

# lab scripts: syntax only (read_path.sh writes a 256 MiB file, not run here)
sh -n read_path.sh || fail "read_path.sh syntax"
[ "$(./nvme_irqs.sh)" -ge 0 ] 2>/dev/null || fail "nvme_irqs.sh"

echo "test: OK"
