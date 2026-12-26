#!/bin/sh
# Checks the claims of chapter 19 that can be verified without root.
set -e
B=build
LAST=$(($(nproc) - 1))

# clocks: every clock is readable, the coarse clocks have tick resolution.
$B/clocks > $B/clocks.txt
grep -q '^CLOCK_MONOTONIC_RAW ' $B/clocks.txt
grep -q '^CLOCK_MONOTONIC_COARSE .* [0-9]* ns$' $B/clocks.txt
grep -q '^HZ = [0-9]' $B/clocks.txt

# clockcost: coarse clocks never enter the kernel, so they are cheaper
# than CLOCK_PROCESS_CPUTIME_ID, which always does.
$B/clockcost 50000 > $B/clockcost.txt
COARSE=$(awk '/^CLOCK_MONOTONIC_COARSE/ {print int($2)}' $B/clockcost.txt)
CPUT=$(awk '/^CLOCK_PROCESS_CPUTIME_ID/ {print int($2)}' $B/clockcost.txt)
[ "$COARSE" -lt "$CPUT" ] || { echo "coarse $COARSE ns >= cputime $CPUT ns"; exit 1; }

# multshift: HPET at 14.318 MHz has a 69.84 ns period and wraps in 300 s.
$B/multshift > $B/multshift.txt
grep -q '^hpet .*wrap     300.0 s.*ns/cycle 69.841' $B/multshift.txt

# ntpstate: adjtimex() in read-only mode works without privileges.
$B/ntpstate 0.5 > $B/ntpstate.txt
grep -q '^freq ' $B/ntpstate.txt
grep -q 'MONOTONIC vs RAW rate' $B/ntpstate.txt

# tickgap: on a busy CPU most interruptions are 1/HZ apart.
HZ=$(awk '/^HZ =/ {print $3}' $B/clocks.txt)
# Foreign interruptions on a loaded host add extra gaps and pull the median
# down, so measure up to three times before giving up.
EXP=$((1000000 / HZ))
for try in 1 2 3; do
	$B/tickgap $LAST 0.5 > $B/tickgap.txt
	MED=$(awk '/^distance between gaps/ {print int($5)}' $B/tickgap.txt)
	[ "$MED" -ge $((EXP * 9 / 10)) ] && [ "$MED" -le $((EXP * 11 / 10)) ] && break
	[ $try -eq 3 ] &&
		{ echo "median gap distance $MED us, expected ~$EXP us"; exit 1; }
done

# wheel: the model reproduces the granularity table of kernel/time/timer.c.
$B/wheel > $B/wheel.txt
grep -Eq '^ +100 +1 .* 8 ms' $B/wheel.txt
grep -Eq '^ +5000 +3 .* 512 ms' $B/wheel.txt
$B/wheel 0 1 64 512 4096 | awk 'NR > 2 && $(NF-1) + 0 < 0 {exit 1}'

# sleepjitter: sleeps are never short, and the default 50 us slack shows
# up in the median of a 100 us sleep.
$B/sleepjitter 100 > $B/sleepjitter.txt
if grep -q 'overshoot median *-' $B/sleepjitter.txt; then echo "sleep too short"; exit 1; fi
ADD=$(awk '/slack adds/ {print int($6)}' $B/sleepjitter.txt)
[ "$ADD" -ge 30 ] || { echo "slack adds only $ADD us"; exit 1; }

# posixtimer: a 10 ms stall of a 1 ms timer is reported as ~9 overruns.
$B/posixtimer > $B/posixtimer.txt
OVR=$(awk '/^signal 4:/ {gsub(",", "", $6); print $6}' $B/posixtimer.txt)
[ "$OVR" -ge 7 ] && [ "$OVR" -le 12 ] || { echo "overrun $OVR, expected ~9"; exit 1; }
grep -q 'ClockID: 1' $B/posixtimer.txt

# tfd: the same stall makes read() return ~10 expirations.
$B/tfd > $B/tfd.txt 2>&1
N=$(awk '/^wakeup 4:/ {print $4}' $B/tfd.txt)
[ "$N" -ge 8 ] && [ "$N" -le 13 ] || { echo "timerfd read $N, expected ~10"; exit 1; }
grep -q 'Resource temporarily unavailable' $B/tfd.txt

# tfdcancel: without a clock change nothing happens.
$B/tfdcancel 1 | grep -q 'no clock change'

cat $B/clocks.txt $B/clockcost.txt $B/tickgap.txt $B/sleepjitter.txt $B/posixtimer.txt $B/tfd.txt
echo "test: OK"
