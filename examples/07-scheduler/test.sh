#!/usr/bin/env bash
# Checks that the examples behave as described in chapter 07.
set -euo pipefail
cd "$(dirname "$0")"
B=build
fail() { echo "FAIL: $*" >&2; exit 1; }

# sched_attr: weights from the nice table, custom slice, permission rules
out=$($B/sched_attr)
echo "$out" | grep -q '^initial .*SCHED_OTHER .*weight=1024 ' || fail "sched_attr: initial"
echo "$out" | grep -q '^nice 5 .*stat.prio= 25 weight=335 ' || fail "sched_attr: nice 5"
echo "$out" | grep -q '^nice 5, slice 10 ms .*slice=10000000 ns' || fail "sched_attr: slice"
if [ "$(id -u)" -ne 0 ]; then
	echo "$out" | grep -q '^nice 0 (raise back) .*Operation not permitted' \
		|| fail "sched_attr: raising priority allowed"
	echo "$out" | grep -q '^SCHED_FIFO 10 .*Operation not permitted' || fail "sched_attr: FIFO"
fi
echo "$out" | grep -q '^SCHED_IDLE .*weight=3 ' || fail "sched_attr: SCHED_IDLE weight"
echo "sched_attr ok"

# nice_share: measured CPU shares follow the weights (within 5 points)
out=$($B/nice_share -t 2 0 5)
echo "$out" | awk '$1=="0"||$1=="5" { e=$3+0; m=$4+0; d=e-m; if (d<0) d=-d; if (d>5) bad=1; n++ }
	END { exit (n==2 && !bad) ? 0 : 1 }' || fail "nice_share: shares $out"
echo "nice_share ok"

# pingpong: every round trip blocks side A at least once
out=$($B/pingpong -n 20000)
v=$(echo "$out" | sed -nE 's/.*voluntary ([0-9]+), involuntary ([0-9]+)/\1/p')
i=$(echo "$out" | sed -nE 's/.*voluntary ([0-9]+), involuntary ([0-9]+)/\2/p')
[ $((v + i)) -ge 19000 ] || fail "pingpong: too few switches: $out"
echo "pingpong ok"

# wakeup_lat: runs and reports a median
$B/wakeup_lat -H -n 200 | grep -q 'median' || fail "wakeup_lat"
echo "wakeup_lat ok"

# affinity: the task really moves to the CPU it is pinned to
out=$($B/affinity 2>&1)
echo "$out" | grep -qE '^pinned to ([0-9]+): running on CPU \1,' || fail "affinity: $out"
echo "$out" | grep -q 'empty mask: Invalid argument' || fail "affinity: empty mask"
echo "affinity ok"

# balance: runs
$B/balance -t 1 2 | grep -q 'migrations' || fail "balance"
echo "balance ok"

# rt_hog and dl_task need CAP_SYS_NICE: without it they must report EPERM
if [ "$(id -u)" -ne 0 ]; then
	out=$($B/rt_hog -t 1 || true)
	echo "$out" | grep -q 'SCHED_FIFO: Operation not permitted' || fail "rt_hog: $out"
	out=$($B/dl_task -t 1 || true)
	echo "$out" | grep -q 'SCHED_DEADLINE: Operation not permitted' || fail "dl_task: $out"
	echo "rt_hog, dl_task ok (EPERM without CAP_SYS_NICE)"
fi
echo "all ok"
