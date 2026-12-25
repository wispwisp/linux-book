// nolibc_hello.c - a program without libc: _start, write(2), exit_group(2).
// Build: gcc -O2 -static -nostdlib -fno-stack-protector -o hello nolibc_hello.c

#define SYS_write      1
#define SYS_exit_group 231

static long sys3(long nr, long a1, long a2, long a3)
{
	long ret;

	__asm__ volatile ("syscall"
			  : "=a" (ret)
			  : "a" (nr), "D" (a1), "S" (a2), "d" (a3)
			  : "rcx", "r11", "memory");
	return ret;
}

static __attribute__((noreturn)) void sys_exit_group(int code)
{
	__asm__ volatile ("syscall" : : "a" (SYS_exit_group), "D" (code));
	__builtin_unreachable();
}

// ANCHOR: start
// The kernel jumps here (the ELF entry point) with rsp pointing at argc.
// No libc ran before us: no stdio, no errno, no atexit handlers.
void _start(void)
{
	static const char msg[] = "hello without libc\n";
	long n = sys3(SYS_write, 1, (long)msg, sizeof(msg) - 1);

	sys_exit_group(n == sizeof(msg) - 1 ? 0 : 1);
}
// ANCHOR_END: start
