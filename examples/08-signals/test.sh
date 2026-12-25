#!/usr/bin/env bash
# Checks that the examples behave as described in chapter 08.
set -euo pipefail
cd "$(dirname "$0")"
B=build
fail() { echo "FAIL: $*" >&2; exit 1; }

# sigstate: private vs shared pending, blocked, ignored, caught masks
out=$($B/sigstate)
echo "$out" | tail -5 | grep -q '^SigPnd:	0000000000000800$' || fail "sigstate: SigPnd"
echo "$out" | grep -q '^ShdPnd:	0000000000004000$' || fail "sigstate: ShdPnd"
echo "$out" | grep -q '^SigBlk:	0000000000004800$' || fail "sigstate: SigBlk"
# SIGPIPE etc. may be ignored by the caller (ignored dispositions survive exec)
ign=$(echo "$out" | tail -5 | sed -n 's/^SigIgn:\t//p')
[ $((16#$ign & 2)) -ne 0 ] || fail "sigstate: SigIgn $ign"
echo "$out" | grep -q '^SigCgt:	0000000000000200$' || fail "sigstate: SigCgt"
echo "sigstate ok"

# coalesce: one instance of each standard signal, all real-time ones, by number
out=$($B/coalesce)
echo "$out" | grep -q '^delivered 8 signals' || fail "coalesce: count"
order=$(echo "$out" | awk '/^  /{printf "%s:%s ", $1, $NF}')
[ "$order" = "SIGUSR1:value=0 SIGUSR2:value=0 SIGRTMIN+0:value=10 SIGRTMIN+0:value=20 SIGRTMIN+0:value=30 SIGRTMIN+1:value=1 SIGRTMIN+1:value=2 SIGRTMIN+1:value=3 " ] \
	|| fail "coalesce: order $order"
out=$($B/coalesce -n)
order=$(echo "$out" | awk '/^  /{printf "%s ", $1}')
[ "$order" = "SIGRTMIN+1 SIGRTMIN+1 SIGRTMIN+1 SIGRTMIN+0 SIGRTMIN+0 SIGRTMIN+0 SIGUSR2 SIGUSR1 " ] \
	|| fail "coalesce -n: order $order"
echo "coalesce ok"

# defaults: terminate, ignore, stop/continue
out=$($B/defaults)
echo "$out" | grep -q '^TERM .*terminated by signal 15' || fail "defaults: TERM"
echo "$out" | grep -q '^SEGV .*terminated by signal 11' || fail "defaults: SEGV"
echo "$out" | grep -q '^CHLD .*ignored' || fail "defaults: CHLD"
echo "$out" | grep -q '^WINCH .*ignored' || fail "defaults: WINCH"
echo "$out" | grep -q '^STOP .*stopped by signal 19, continued' || fail "defaults: STOP"
echo "$out" | grep -q '^RTMIN+0 .*terminated by signal 34' || fail "defaults: RTMIN"
echo "defaults ok"

# frame: restorer is mov $15,%rax; syscall; ud2 is skipped by editing rip
out=$($B/frame)
echo "$out" | grep -q 'code there:      48 c7 c0 0f 00 00 00 0f 05' || fail "frame: restorer"
echo "$out" | grep -q '^  ucontext .*(+8)' || fail "frame: ucontext offset"
echo "$out" | grep -q '^survived ud2' || fail "frame: ud2"
echo "frame ok"

# eintr: EINTR without SA_RESTART, transparent restart with it
$B/eintr norestart | grep -q 'errno=EINTR after 1' || fail "eintr: norestart"
$B/eintr restart | grep -q 'read: 4 bytes after 2' || fail "eintr: restart"
$B/eintr signal | grep -q 'SA_RESTART is set' || fail "eintr: signal()"
echo "eintr ok"

# stopcont: restart_syscall keeps the deadline; a handler gives EINTR
$B/stopcont | grep -q '= 0 after 1.0' || fail "stopcont: restart"
$B/stopcont handler | grep -q 'errno=EINTR after 0.6' || fail "stopcont: handler"
echo "stopcont ok"

# rtqueue: RLIMIT_SIGPENDING limits sigqueue() but not kill()
out=$($B/rtqueue)
echo "$out" | grep -q '5 queued, 3 failed with EAGAIN' || fail "rtqueue: limit $out"
echo "$out" | grep -q 'returns 0' || fail "rtqueue: kill"
echo "$out" | grep -q 'handler ran 5 times' || fail "rtqueue: delivered"
echo "rtqueue ok"

# altstack: the handler runs only on the alternate stack
$B/altstack alt | grep -q 'exited with 42' || fail "altstack: alt"
$B/altstack noalt | grep -q 'killed by signal 11' || fail "altstack: noalt"
echo "altstack ok"

# sigwait_thread: one thread takes every signal
out=$($B/sigwait_thread)
st=$(echo "$out" | sed -nE 's/^signal thread tid=([0-9]+).*/\1/p')
[ "$(echo "$out" | grep -c "^tid=$st got")" -eq 3 ] || fail "sigwait_thread: $out"
echo "$out" | grep -q "tid $st SigBlk:	0000000000000000" || fail "sigwait_thread: mask"
echo "sigwait_thread ok"

# sigfd: all three children are reaped, the loop ends on SIGTERM
out=$($B/sigfd)
[ "$(echo "$out" | grep -c 'reaped pid')" -eq 3 ] || fail "sigfd: reaped"
echo "$out" | grep -q 'sigmask:	0000000000014200' || fail "sigfd: fdinfo"
echo "$out" | grep -q '^SIGTERM: leaving' || fail "sigfd: TERM"
echo "sigfd ok"
echo "all ok"
