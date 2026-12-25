#!/bin/sh
# Run the chapter 03 examples and check that they behave as the text says.
set -eu
B=build
fail() { echo "FAIL: $*" >&2; exit 1; }

# raw syscalls: success value, -EBADF, errno via syscall(2), -ENOSYS
out=$($B/raw_syscall)
echo "$out" | grep -q '^raw write        -> 23$' || fail raw_syscall write
echo "$out" | grep -q 'raw write(42)    -> -9 ' || fail raw_syscall EBADF
echo "$out" | grep -q 'errno=9 ' || fail raw_syscall errno
echo "$out" | grep -q 'raw syscall 1000 -> -38 ' || fail raw_syscall ENOSYS

# privileged instructions and kernel addresses kill the process
[ "$($B/privileged | grep -c 'killed by SIGSEGV')" -eq 4 ] || fail privileged

# SYSCALL puts the return address into rcx and rflags into r11
$B/clobber >/dev/null || fail clobber

# a static binary without libc: exactly execve, write, exit_group
[ "$($B/nolibc_hello)" = "hello without libc" ] || fail nolibc_hello
if command -v strace >/dev/null; then
	n=$(strace -qq -o /dev/stdout $B/nolibc_hello | grep -c '^[a-z_]*(' || true)
	[ "$n" -eq 3 ] || fail "nolibc_hello: expected 3 syscalls, got $n"
fi

# vDSO: dump is an ELF with __vdso_clock_gettime; direct call works
$B/vdso_dump $B/vdso.so >/dev/null || fail vdso_dump
head -c 4 $B/vdso.so | od -c | grep -q 'E   L   F' || fail "vdso.so: not ELF"
$B/vdso_call >/dev/null || fail vdso_call
# COARSE clocks never leave the vDSO, CPU-time clocks always enter the kernel
if command -v strace >/dev/null; then
	t=$(strace -qq -e trace=clock_gettime $B/clock_kinds 2>&1 >/dev/null)
	echo "$t" | grep -q 'CLOCK_PROCESS_CPUTIME_ID' || fail "clock_kinds: no CPUTIME syscall"
	! echo "$t" | grep -q 'MONOTONIC_COARSE' || fail "clock_kinds: COARSE entered the kernel"
fi

# mini strace sees write(1, ..., 19) = 0x13 and the exit
$B/mini_strace $B/nolibc_hello 2>&1 >/dev/null | grep -q '^write(0x1, .*, 0x13) = 0x13$' \
	|| fail mini_strace write
$B/mini_strace $B/nolibc_hello 2>&1 >/dev/null | grep -q '+++ exited with 0 +++' \
	|| fail mini_strace exit

# seccomp filter turns getppid into EPERM
$B/seccomp_filter >/dev/null || fail seccomp_filter

# the benchmark runs (timings are machine-specific, not checked)
$B/syscall_cost >/dev/null || fail syscall_cost

# SYSCALL_DEFINE3 expands into __x64_sys_demo -> __se_sys_demo -> __do_sys_demo
grep -q 'return __se_sys_demo(regs->di, regs->si, regs->dx)' $B/sysdef_demo.i \
	|| fail "sysdef_demo.i: no __x64_sys_demo stub"

echo "examples/03-syscalls: all tests passed"
