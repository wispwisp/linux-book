#!/bin/sh
# Run the chapter 16 examples and check that they behave as the text says.
set -eu
cd "$(dirname "$0")"
B=build
fail() { echo "FAIL: $*" >&2; exit 1; }
has() { echo "$1" | grep -q -- "$2" || fail "$3: expected '$2' in: $1"; }

out=$($B/blockread)
has "$out" 'state S, wchan anon_pipe_read' blockread
has "$out" 'read() returned 7 after 0.3' blockread

out=$($B/nonblock $B/nb.dat)
has "$out" 'read(empty pipe, O_NONBLOCK)             -> -1 EAGAIN' nonblock
has "$out" '65536 bytes, then EAGAIN' nonblock
has "$out" 'O_NONBLOCK on dup() after clearing       -> cleared' nonblock
has "$out" 'preadv2(file, RWF_NOWAIT), not cached    -> -1 EAGAIN' nonblock
has "$out" 'pread(file, O_NONBLOCK), not cached      -> 4096' nonblock
has "$out" 'preadv2(file, RWF_NOWAIT), cached        -> 4096' nonblock

out=$($B/pollfile Makefile)
has "$out" 'file revents 0x5, empty pipe revents 0x0' pollfile
has "$out" 'epoll_ctl(ADD, file) = -1 EPERM' pollfile

out=$($B/pollscale 10 1000)
echo "$out" | awk 'NR == 3 && !($2 > 5 * $4 && $3 > 5 * $4) { exit 1 }' ||
	fail "pollscale: select/poll should be much slower than epoll at 1000 fds: $out"

out=$($B/epollclose)
has "$out" 'after close(3): epoll_wait = 1, data.fd = 3' epollclose
has "$out" 'EPOLL_CTL_DEL fd 3: EBADF' epollclose
has "$out" 'EPOLL_CTL_DEL fd 6: ENOENT' epollclose
has "$out" 'after close(6): epoll_wait = 0' epollclose

out=$($B/epollet)
has "$out" 'level-triggered: \[event, read 4\] \[event, read 4\] \[event, read 2\] \[no event\] | after write: 1' epollet
has "$out" 'edge-triggered : \[event, read 4\] \[no event\] \[no event\] \[no event\] | after write: 1' epollet
has "$out" 'one-shot       : \[event, read 4\] \[no event\] \[no event\] \[no event\] | after write: 0' epollet

out=$($B/epollherd)
has "$out" 'default:         8 of 8 threads woke up' epollherd
has "$out" 'EPOLLEXCLUSIVE:  1 of 8' epollherd

out=$($B/sigio)
has "$out" 'SIGIO #3: si_fd 3, si_code POLL_IN, read 4 bytes' sigio

# io_uring: either it works, or the sandbox forbids it (exit code 77)
rc=0; out=$($B/uring_raw Makefile) || rc=$?
if [ $rc -eq 77 ]; then
	has "$out" 'io_uring_setup: Operation not permitted (EPERM)' uring_raw
else
	[ $rc -eq 0 ] || fail "uring_raw exit $rc"
	has "$out" 'io_uring_enter: submitted 2' uring_raw
	has "$out" 'cqe: user_data 1, res 0' uring_raw
	has "$out" 'cqe: user_data 2, res 63' uring_raw
fi
rc=0; out=$($B/uring_cat Makefile) || rc=$?
if [ $rc -eq 77 ]; then
	has "$out" 'Operation not permitted' uring_cat
else
	[ $rc -eq 0 ] || fail "uring_cat exit $rc"
	has "$out" 'checksum matches read()' uring_cat
fi
echo "chapter 16 examples: OK"
