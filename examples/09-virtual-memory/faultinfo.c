// Provoke different memory access errors and print what the CPU and the
// kernel reported: trap number, page fault error code, si_code, si_addr.
#define _GNU_SOURCE
#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <ucontext.h>
#include <unistd.h>

static sigjmp_buf env;
static volatile sig_atomic_t trapno, err, code;
static void *volatile addr;

static void handler(int sig, siginfo_t *si, void *uc_)
{
	ucontext_t *uc = uc_;

	(void)sig;
	trapno = uc->uc_mcontext.gregs[REG_TRAPNO];
	err = uc->uc_mcontext.gregs[REG_ERR];
	code = si->si_code;
	addr = si->si_addr;
	siglongjmp(env, 1);
}

static const char *code_name(int c)
{
	switch (c) {
	case SEGV_MAPERR: return "SEGV_MAPERR";
	case SEGV_ACCERR: return "SEGV_ACCERR";
	case SI_KERNEL:   return "SI_KERNEL";
	default:          return "?";
	}
}

/* Decode the x86 page fault error code (arch/x86/include/asm/trap_pf.h). */
static void decode(long e, char *buf)
{
	sprintf(buf, "%s|%s|%s%s",
		e & 1 ? "PROT" : "NOTPRESENT",
		e & 2 ? "WRITE" : "READ",
		e & 4 ? "USER" : "KERNEL",
		e & 16 ? "|INSTR" : "");
}

static void try(const char *what, void (*fn)(void))
{
	char buf[64];

	if (sigsetjmp(env, 1) == 0) {
		fn();
		printf("%-12s no fault\n", what);
		return;
	}
	if (trapno == 14) {
		decode(err, buf);
		printf("%-12s #PF err=0x%02x %-26s %-11s addr=%p\n",
		       what, (int)err, buf, code_name(code), addr);
	} else {
		printf("%-12s trap=%d (#GP)%30s %-11s addr=%p\n",
		       what, (int)trapno, "", code_name(code), addr);
	}
}

static char *ro_page, *none_page, *data_page;

/* volatile: keep the compiler from reasoning about these addresses */
static volatile uintptr_t null16 = 16;
static volatile uintptr_t kaddr = 0xffffffff81000000UL;
static volatile uintptr_t noncanon = 0x0000800000000000UL;

static void read_null(void)     { (void)*(volatile char *)null16; }
static void write_ro(void)      { *(volatile char *)ro_page = 1; }
static void read_none(void)     { (void)*(volatile char *)none_page; }
static void exec_data(void)     { ((void (*)(void))data_page)(); }
static void read_kernel(void)   { (void)*(volatile char *)kaddr; }
static void read_noncanon(void) { (void)*(volatile char *)noncanon; }

int main(void)
{
	struct sigaction sa;
	long pg = sysconf(_SC_PAGESIZE);

	memset(&sa, 0, sizeof(sa));
	sa.sa_sigaction = handler;
	sa.sa_flags = SA_SIGINFO | SA_NODEFER;
	sigaction(SIGSEGV, &sa, NULL);

	ro_page = mmap(NULL, pg, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	none_page = mmap(NULL, pg, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	data_page = mmap(NULL, pg, PROT_READ | PROT_WRITE,
			 MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	(void)*(volatile char *)ro_page;	/* map the zero page read-only */
	data_page[0] = (char)0xc3;		/* "ret", but the page is not executable */

	try("read NULL+16", read_null);
	try("write r/o", write_ro);
	try("read none", read_none);
	try("exec data", exec_data);
	try("read kernel", read_kernel);
	try("noncanonical", read_noncanon);
	return 0;
}
