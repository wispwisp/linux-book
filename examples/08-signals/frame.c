// frame: look at the signal frame the kernel builds on the user stack.
#define _GNU_SOURCE
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/auxv.h>
#include <ucontext.h>
#include <unistd.h>

static uintptr_t main_sp;

static void handler(int sig, siginfo_t *si, void *ctx)
{
	ucontext_t *uc = ctx;
	greg_t *g = uc->uc_mcontext.gregs;
	void **pretcode = (void **)((char *)uc - sizeof(void *));
	unsigned char *code = *pretcode;
	int local;

	/* printf() is not async-signal-safe; here the signal is synchronous
	 * (raise() from main), so we know exactly what we interrupted. */
	printf("signal %d, si_code=%d (SI_TKILL=%d), si_pid=%d\n",
	       sig, si->si_code, SI_TKILL, si->si_pid);
	printf("main() stack   ~ %#lx\n", (unsigned long)main_sp);
	printf("interrupted at   rip=%#llx rsp=%#llx\n",
	       (unsigned long long)g[REG_RIP], (unsigned long long)g[REG_RSP]);
	printf("frame (pretcode) %p  = interrupted rsp - %lld\n", (void *)pretcode,
	       (long long)(g[REG_RSP] - (uintptr_t)pretcode));
	printf("  ucontext       %p  (+%td)\n", (void *)uc, (char *)uc - (char *)pretcode);
	printf("  siginfo        %p  (+%td)\n", (void *)si, (char *)si - (char *)pretcode);
	printf("  fpstate        %p  (+%td)\n", (void *)uc->uc_mcontext.fpregs,
	       (char *)uc->uc_mcontext.fpregs - (char *)pretcode);
	printf("handler local    %p  (below the frame)\n", (void *)&local);
	printf("return address   %p = %p (__builtin_return_address)\n",
	       *pretcode, __builtin_return_address(0));
	printf("code there:      ");
	for (int i = 0; i < 9; i++)
		printf("%02x ", code[i]);
	printf("\n");
	printf("saved mask word  %#lx (blocked before the signal)\n",
	       *(unsigned long *)&uc->uc_sigmask);
}

/* SIGILL handler: skip the 2-byte ud2 instruction by editing the saved rip. */
static void skip_ud2(int sig, siginfo_t *si, void *ctx)
{
	ucontext_t *uc = ctx;

	(void)sig;
	printf("SIGILL at %p, rip=%#llx: skipping 2 bytes\n", si->si_addr,
	       (unsigned long long)uc->uc_mcontext.gregs[REG_RIP]);
	uc->uc_mcontext.gregs[REG_RIP] += 2;
}

int main(void)
{
	struct sigaction sa = { .sa_sigaction = handler, .sa_flags = SA_SIGINFO };
	struct sigaction cur;
	int here;

	main_sp = (uintptr_t)&here;
	sigaction(SIGUSR1, &sa, NULL);
	sigaction(SIGUSR1, NULL, &cur);
	printf("AT_MINSIGSTKSZ   %lu\n", getauxval(AT_MINSIGSTKSZ));
	printf("sa_restorer      %p, sa_flags=%#x (SA_RESTORER=%#x)\n",
	       (void *)cur.sa_restorer, cur.sa_flags, 0x04000000);

	raise(SIGUSR1);

	sa.sa_sigaction = skip_ud2;
	sigaction(SIGILL, &sa, NULL);
	__asm__ volatile("ud2");
	printf("survived ud2: execution continued after the instruction\n");
	return 0;
}
