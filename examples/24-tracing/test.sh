#!/bin/sh
# test.sh - check that the examples behave as the chapter describes.
set -e
B=${1:-build}
fail() { echo "FAIL: $*" >&2; exit 1; }

# minift: function tracer sees every call, graph tracer nests them.
out=$($B/minift)
echo "$out" | grep -q '^mcount records: 3, converted to NOP: 3' || fail "minift init"
[ "$(echo "$out" | grep -c '  leaf <-middle')" = 4 ] || fail "minift function"
out=$($B/minift -g)
echo "$out" | grep -q '^ *| work() {' || fail "minift graph entry"
echo "$out" | grep -q 'us  |     leaf(); /\* = 7 \*/' || fail "minift graph leaf"
echo "$out" | grep -q '} /\* work = 16 \*/' || fail "minift graph exit"
out=$($B/minift 'mid*')
echo "$out" | grep -q '^enabled: 1' || fail "minift filter"
[ "$(echo "$out" | grep -c ' <-')" = 2 ] || fail "minift filter events"

# bptrace: an int3 breakpoint at step() is hit five times.
off=0x$(nm $B/target | awk '$3 == "step" { print $1 }')
out=$($B/bptrace "$off" $B/target)
echo "$out" | grep -q 'original byte 0xf3' || fail "bptrace endbr64"
echo "$out" | grep -q '^hit 5: .* rdi=4$' || fail "bptrace hits"
echo "$out" | grep -q '^sum = 30$' || fail "bptrace target output"
echo "$out" | grep -q 'target exited with 0, 5 hits' || fail "bptrace exit"

# perf_event_open and bpf(2) may be forbidden for an unprivileged user
# (perf_event_paranoid, unprivileged_bpf_disabled, seccomp): exit code 77.
run() {
	rc=0
	out=$("$@" 2>&1) || rc=$?
	[ $rc = 77 ] && { echo "skip: $*: $out"; return 1; }
	[ $rc = 0 ] || fail "$*: exit $rc: $out"
	return 0
}
if run $B/perfcount; then
	echo "$out" | grep -q 'page-faults' || fail "perfcount"
fi
if run $B/perfsample; then
	echo "$out" | grep -q '%  hot$' || fail "perfsample"
fi
if run $B/bpfcount; then
	echo "$out" | grep -q "^PACKET_HOST packets: 5," || fail "bpfcount"
	run $B/bpfcount --bad
	echo "$out" | grep -q "invalid mem access 'map_value_or_null'" || fail "verifier"
fi
echo "all tests passed"
