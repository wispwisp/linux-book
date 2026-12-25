#!/bin/sh
# Run the chapter 13 examples and check that they behave as the text says.
set -eu
cd "$(dirname "$0")"
B=build
fail() { echo "FAIL: $*" >&2; exit 1; }
has() { echo "$1" | grep -q -- "$2" || fail "$3: expected '$2' in: $1"; }

# pipe: slots and merging decide how many bytes fit
out=$($B/pipecap 1 3000 4096)
has "$out" 'chunk=1 .* bytes=65536 ' pipecap
has "$out" 'chunk=3000 .* writes=16 .* bytes=48000 ' pipecap
has "$out" 'capacity=65536' pipecap
has "$($B/pipecap -s 100000)" '-> 131072' "pipecap resize"
has "$($B/pipecap -s 1)" '-> 4096' "pipecap resize to minimum"

# pipe: writes up to PIPE_BUF are never split, larger ones can be
has "$($B/pipeatomic 4096 4 300)" 'torn_runs=0$' "pipeatomic 4096"
out=$($B/pipeatomic 200000 4 20)
echo "$out" | grep -Eq 'torn_runs=[1-9]' || fail "pipeatomic 200000: $out"

# UNIX sockets
out=$($B/boundaries)
has "$out" 'SOCK_STREAM     first read=10 "helloworld"' boundaries
has "$out" 'SOCK_SEQPACKET  first read=5 "hello"  second read=5 "world"' boundaries
has "$out" 'SOCK_DGRAM      first read=5 "hello"  second read=5 "world"' boundaries

out=$($B/fdpass)
has "$out" 'child .* read "345" offset now 6' fdpass
has "$out" 'parent .* read "678" offset now 9' fdpass

out=$($B/peercred)
client=$(echo "$out" | sed -n 's/.*client pid=\([0-9]*\).*/\1/p')
has "$out" "SO_PEERCRED:     pid=$client " peercred
has "$out" "SCM_CREDENTIALS: pid=$client " peercred
has "$out" '@ipc-demo-' peercred

# shared memory
out=$($B/shmposix)
has "$out" 'parent reads: "written by child' shmposix
has "$out" 'after shm_unlink: gone' shmposix
has "$out" '(deleted)' shmposix

out=$($B/memfd)
has "$out" 'F_GET_SEALS = 0xf' memfd
has "$out" 'write()  *Operation not permitted' memfd
has "$out" 'mmap(PROT_READ, MAP_SHARED)  *ok' memfd
has "$out" 'contents: "frozen data"' memfd

has "$($B/psync mutex 200000)" 'expected=400000 counter=400000' psync

# System V
out=$($B/sysvshm)
has "$out" '/SYSV' sysvshm
has "$out" ' dest' sysvshm
has "$out" 'p still reads "hello"' sysvshm
has "$out" 'after shmdt: shmctl(IPC_STAT) = -1' sysvshm
out=$($B/sysvshm ids 70)
first=$(echo "$out" | head -1 | sed 's/.*seq=\([0-9]*\).*/\1/')
last=$(echo "$out" | tail -1 | sed 's/.*seq=\([0-9]*\).*/\1/')
[ "$last" -gt "$first" ] || fail "sysvshm ids: sequence did not grow: $out"

out=$($B/sysvsem)
has "$out" 'take both when sem1=0: Resource temporarily unavailable, sem0=1 sem1=0' sysvsem
has "$out" 'semncnt(sem1)=1' sysvsem
has "$out" 'no SEM_UNDO: after child exit: sem0=0' sysvsem
has "$out" 'SEM_UNDO:    after child exit: sem0=1' sysvsem

out=$($B/sysvmsg)
has "$out" 'msgrcv(type=  2, size=64): type=2 "normal job"' sysvmsg
has "$out" 'msgrcv(type= -2, size=64): type=1 "urgent job A"' sysvmsg
has "$out" 'msgrcv(type=  0, size= 4): Argument list too long' sysvmsg

# POSIX semaphores and message queues
has "$($B/psem)" 'child: got the semaphore' psem
out=$($B/pmq)
has "$out" 'QSIZE:32 ' pmq
has "$(echo "$out" | grep '^prio' | tr '\n' ' ')" \
	'prio 5: alarm A prio 5: alarm B prio 3: status prio 1: log line' pmq

# eventfd
out=$($B/efd)
has "$out" 'eventfd-count:                7' efd
has "$(echo "$out" | grep 'read ->' | tr '\n' ' ')" \
	'read -> 7   read -> Resource temporarily unavailable   read -> 1   read -> 1   read -> 1' efd

# benchmark: format only, the numbers depend on the machine
out=$($B/ipcbench lat 2000)
for m in pipe 'unix stream' eventfd 'sysv msg' 'posix mq' 'shm \+ futex'; do
	echo "$out" | grep -Eq "^$m +[0-9.]+ us/round trip" || fail "ipcbench $m: $out"
done
echo "$($B/ipcbench bw 16)" | grep -Eq '^pipe +[0-9]+ MiB/s' || fail "ipcbench bw"

echo "chapter 13 examples: OK"
