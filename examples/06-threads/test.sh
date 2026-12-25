#!/usr/bin/env bash
# Checks that the examples behave as described in chapter 06.
set -euo pipefail
cd "$(dirname "$0")"
B=build
fail() { echo "FAIL: $*" >&2; exit 1; }

# raw_thread: same getpid, different gettid, shared memory, CLEARTID zeroes the word
out=$($B/raw_thread)
pids=$(echo "$out" | grep 'getpid()=' | sed -E 's/.*getpid\(\)=([0-9]+).*/\1/' | sort -u | wc -l)
[ "$pids" -eq 1 ] || fail "raw_thread: getpid differs"
tids=$(echo "$out" | grep 'getpid()=' | sed -E 's/.*gettid\(\)=([0-9]+).*/\1/' | sort -u | wc -l)
[ "$tids" -eq 2 ] || fail "raw_thread: gettid not distinct"
echo "$out" | grep -q '^parent .*counter=101' || fail "raw_thread: memory not shared"
echo "$out" | grep -q 'Threads:	2' || fail "raw_thread: Threads != 2"
echo "$out" | grep -q 'child_tid_word=0' || fail "raw_thread: CLEARTID"
echo "raw_thread ok"

# raw_process: without CLONE_THREAD the child has its own PID
out=$($B/raw_process)
[ "$(echo "$out" | grep 'getpid()=' | sed -E 's/.*getpid\(\)=([0-9]+).*/\1/' | sort -u | wc -l)" -eq 2 ] \
	|| fail "raw_process: same pid"
echo "$out" | grep -q '^parent .*counter=101' || fail "raw_process: memory not shared"
echo "raw_process ok"

# leader_exit: the leader is a zombie while the second thread runs; exit code 0
out=$($B/leader_exit)
echo "$out" | grep -q 'State:	Z (zombie)' || fail "leader_exit: leader not zombie"
echo "leader_exit ok"

# exec_thread: after execve() from a thread, gettid() == old PID and one thread left
out=$($B/exec_thread)
p1=$(echo "$out" | sed -nE 's/^before: main +getpid\(\)=([0-9]+).*/\1/p')
echo "$out" | grep -q "^after:  getpid()=$p1 gettid()=$p1 " || fail "exec_thread: pid not kept"
echo "$out" | grep -q 'Threads:	1' || fail "exec_thread: threads left"
echo "exec_thread ok"

# signal_target: kill() handled by the worker, tgkill() stays pending in main
out=$($B/signal_target)
w=$(echo "$out" | sed -nE 's/^worker tid=([0-9]+).*/\1/p')
echo "$out" | grep -q "handled by tid=$w" || fail "signal_target: wrong thread"
echo "$out" | grep -q 'pending in main: yes' || fail "signal_target: tgkill"
echo "signal_target ok"

# named_threads: thread names visible in /proc/<pid>/task/*/comm
$B/named_threads 2 2 > /dev/null &
np=$!
sleep 0.5
grep -q worker-1 /proc/$np/task/*/comm || fail "named_threads: no names"
wait $np
echo "named_threads ok"

# create_join: the thread's return value reaches pthread_join()
$B/create_join | grep -q 'joined, result 42' || fail "create_join"
echo "create_join ok"

# thread_stack: pthread_self() == fs base, the stack VMA carries the guard flag
out=$($B/thread_stack)
echo "$out" | grep -qE 'pthread_self\(\) = (0x[0-9a-f]+), fs base = \1$' || fail "thread_stack: self != fs"
echo "$out" | grep -q 'VmFlags:.* gu' || fail "thread_stack: no gu flag (kernel/glibc without MADV_GUARD_INSTALL?)"
echo "thread_stack ok"

# stack_overflow: the fault address is inside the guard page
$B/stack_overflow | grep -q 'inside the guard page' || fail "stack_overflow"
echo "stack_overflow ok"

# tls_layout: different fs bases, tcb == self == pthread_self, same offsets
out=$($B/tls_layout)
[ "$(echo "$out" | grep -c 'fs base')" -eq 3 ] || fail "tls_layout: 3 threads"
[ "$(echo "$out" | sed -nE 's/^tid [0-9]+: fs base (0x[0-9a-f]+).*/\1/p' | sort -u | wc -l)" -eq 3 ] \
	|| fail "tls_layout: fs bases not distinct"
[ "$(echo "$out" | sed -nE 's/.*&tls_counter.*\((fs-[0-9]+)\).*/\1/p' | sort -u | wc -l)" -eq 1 ] \
	|| fail "tls_layout: offsets differ"
echo "$out" | grep -qE 'self (0x[0-9a-f]+)  pthread_self\(\) \1' || fail "tls_layout: self"
echo "tls_layout ok"

# TLS models: GD calls __tls_get_addr, IE uses GOTTPOFF, LE uses TPOFF32, relaxed has no call
objdump -dr $B/tls_global-dynamic.o | grep -q __tls_get_addr || fail "tls GD"
objdump -dr $B/tls_initial-exec.o | grep -q GOTTPOFF || fail "tls IE"
objdump -dr $B/tls_local-exec.o | grep -q TPOFF32 || fail "tls LE"
objdump -d $B/tls_relaxed | sed -n '/<get_counter>:/,/^$/p' | grep -q __tls_get_addr && fail "tls relax"
readelf -d $B/libtls_ie.so | grep -q STATIC_TLS || fail "tls STATIC_TLS"
[ "$($B/tls_relaxed)" = "lib_counter = 7" ] || fail "tls_relaxed output"
echo "tls models ok"

# futex_basics: EAGAIN on value mismatch, ETIMEDOUT, private/shared keys differ
out=$($B/futex_basics)
echo "$out" | grep -q 'word=1:     -1 EAGAIN' || fail "futex_basics: EAGAIN"
echo "$out" | grep -q '100 ms):     -1 ETIMEDOUT' || fail "futex_basics: ETIMEDOUT"
echo "$out" | grep -q 'shared:     0' || fail "futex_basics: shared wake found a private waiter"
echo "$out" | grep -q 'private:    1' || fail "futex_basics: private wake"
echo "futex_basics ok"

# futex_mutex: exact counter; no system calls without contention
out=$($B/futex_mutex 1 200000)
echo "$out" | grep -q 'futex_wait=0 futex_wake=0' || fail "futex_mutex: syscalls without contention"
$B/futex_mutex 4 200000 > /dev/null || fail "futex_mutex: counter mismatch"
echo "futex_mutex ok"

# futex_cond: every item consumed exactly once
$B/futex_cond 3 20000 > /dev/null || fail "futex_cond"
echo "futex_cond ok"

# robust_mutex: EOWNERDEAD for the robust one, ETIMEDOUT for the normal one
out=$($B/robust_mutex)
echo "$out" | grep -q 'robust word=0x40000000' || fail "robust_mutex: OWNER_DIED"
echo "$out" | grep -q 'lock(robust): EOWNERDEAD' || fail "robust_mutex: EOWNERDEAD"
echo "$out" | grep -q 'timedlock(normal): ETIMEDOUT' || fail "robust_mutex: normal"
echo "robust_mutex ok"

# create_cost: runs and prints three measurements
[ "$($B/create_cost 20 1 | grep -c ' us$')" -eq 3 ] || fail "create_cost"
echo "create_cost ok"

echo "all tests passed"
