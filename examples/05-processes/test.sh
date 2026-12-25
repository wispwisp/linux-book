#!/bin/sh
# Run the chapter 05 examples and check that they behave as the text says.
set -eu
B=build
fail() { echo "FAIL: $*" >&2; exit 1; }

# fork returns twice; the child's write does not reach the parent
out=$($B/fork_twice)
echo "$out" | grep -q '^child:  fork()=0 .* counter=101 ' || fail fork_twice child
echo "$out" | grep -q '^parent: .* counter=100 .* child exit=7$' || fail fork_twice parent
[ "$(echo "$out" | sed -n 's/.*&counter=\(0x[0-9a-f]*\).*/\1/p' | sort -u | wc -l)" -eq 1 ] \
	|| fail "fork_twice: addresses differ"

# five children in five states
out=$($B/task_states)
echo "$out" | grep -q '^busy loop .*R (running)' || fail "task_states R"
echo "$out" | grep -q '^pause() .*S (sleeping)' || fail "task_states S"
echo "$out" | grep -q '^SIGSTOP .*T (stopped)' || fail "task_states T"
echo "$out" | grep -q '^parent of vfork() child .*D (disk sleep)' || fail "task_states D"
echo "$out" | grep -q '^exited, not waited for .*Z (zombie)' || fail "task_states Z"

# clone flags decide what is shared
out=$($B/clone_flags)
echo "$out" | grep -q '^0 (like fork) *value=1 fd 3 still open$' || fail "clone_flags 0"
echo "$out" | grep -q '^CLONE_VM *value=2 fd 3 still open$' || fail "clone_flags VM"
echo "$out" | grep -q '^CLONE_FILES *value=1 fd 3 closed by child$' || fail "clone_flags FILES"
echo "$out" | grep -q '^CLONE_VM|CLONE_FILES *value=2 fd 3 closed by child$' || fail "clone_flags both"

$B/spawn_true || fail spawn_true

# copy-on-write: one fault per written page, none for reads
out=$($B/cow_cost 32)
pages=$(echo "$out" | sed -n 's/^32 MiB = \([0-9]*\) pages.*/\1/p')
echo "$out" | grep -q "first touch: $pages faults" || fail "cow_cost first touch"
echo "$out" | grep -q 'read  all pages: *0 faults' || fail "cow_cost read"
echo "$out" | grep -q "write all pages: *$pages faults" || fail "cow_cost child write"
echo "$out" | grep -q "write after child exit: *$pages faults" || fail "cow_cost reuse"
echo "$out" | grep -q 'write once more: *0 faults' || fail "cow_cost once more"

# what survives execve()
out=$($B/exec_keep)
before=$(echo "$out" | sed -n 's/^before: pid=\([0-9]*\).*/\1/p')
echo "$out" | grep -q "^after : pid=$before .*comm=exe cwd=/tmp$" || fail "exec_keep pid/comm"
echo "$out" | grep -q '^after : fd 3 open, fd 4 (O_CLOEXEC) closed$' || fail "exec_keep fds"
echo "$out" | grep -q '^after : SIGINT=SIG_IGN SIGTERM=SIG_DFL SIGUSR1 blocked, alarm 100s left$' \
	|| fail "exec_keep signals"

# the kernel passes everything after the interpreter as one argument
out=$(cd $B && ./script.sh one)
echo "$out" | grep -q '^argv\[1\] = "-x  --verbose"$' || fail "script argv[1]"
echo "$out" | grep -q '^argv\[2\] = "./script.sh"$' || fail "script argv[2]"
echo "$out" | grep -q '^argv\[3\] = "one"$' || fail "script argv[3]"

# the initial stack: argc, argv, envp, auxv
out=$(cd $B && env -i A=1 ./stack_dump x)
echo "$out" | grep -q '  argc = 2$' || fail "stack_dump argc"
echo "$out" | grep -q 'envp    = 0x[0-9a-f]* "A=1"$' || fail "stack_dump envp"
echo "$out" | grep -q 'AT_EXECFN .* "./stack_dump"$' || fail "stack_dump AT_EXECFN"
echo "$out" | grep -q 'AT_PAGESZ  *0x1000$' || fail "stack_dump AT_PAGESZ"
echo "$out" | grep -q 'AT_NULL  *0x0$' || fail "stack_dump AT_NULL"

# wait status encoding
out=$($B/wait_status)
echo "$out" | grep -q '^_exit(3) *status=0x0300' || fail "wait_status exit"
echo "$out" | grep -q '^_exit(261) *status=0x0500' || fail "wait_status exit(261)"
echo "$out" | grep -q '^kill(SIGTERM) *status=0x000f' || fail "wait_status SIGTERM"
echo "$out" | grep -q '^NULL dereference *status=0x000b' || fail "wait_status SIGSEGV"
echo "$out" | grep -q '^SIGSTOP + WUNTRACED *status=0x137f' || fail "wait_status stopped"
echo "$out" | grep -q '^SIGCONT + WCONTINUED *status=0xffff' || fail "wait_status continued"

# an orphan goes to the nearest subreaper
out=$($B/subreaper -s)
top=$(echo "$out" | sed -n 's/^top: *pid=\([0-9]*\).*/\1/p')
echo "$out" | grep -q "ppid after its parent died: $top$" || fail "subreaper ppid"
echo "$out" | grep -q '^top: *reaped orphan [0-9]*$' || fail "subreaper reap"

# pidfd: poll and waitid
out=$($B/pidfd_wait)
echo "$out" | grep -q '^poll after kill:  1 (revents=POLLIN)$' || fail "pidfd poll"
echo "$out" | grep -q 'code=CLD_KILLED status=15$' || fail "pidfd waitid"

# mini ps sees itself as a child of this shell
$B/mini_ps $$ | grep -q " $$ .* mini_ps$" || fail "mini_ps"

echo "examples/05-processes: all tests passed"
