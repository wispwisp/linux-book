// Thread-local storage on x86-64: every thread has its own fs base, its own
// copy of __thread variables below it, and a TCB header (tcbhead_t) at fs:0.
#define _GNU_SOURCE
#include <asm/prctl.h>
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/auxv.h>
#include <sys/syscall.h>
#include <unistd.h>

__thread int tls_counter = 100;          // initialized: copied from the PT_TLS image
__thread char tls_buf[64];               // zero-initialized part of the block
static pthread_mutex_t print_lock = PTHREAD_MUTEX_INITIALIZER;

static uint64_t fs_word(long off)        // read 8 bytes at %fs:off
{
	uint64_t v;
	__asm__ volatile("mov %%fs:(%1), %0" : "=r"(v) : "r"(off));
	return v;
}

__attribute__((target("fsgsbase")))
static uint64_t read_fsbase_insn(void)    // RDFSBASE: no system call needed
{
	return __builtin_ia32_rdfsbase64();
}

static void *show(void *arg)
{
	unsigned long base;
	syscall(SYS_arch_prctl, ARCH_GET_FS, &base);
	tls_counter += (int)(long)arg;
	pthread_mutex_lock(&print_lock);
	printf("tid %d: fs base %#lx", gettid(), base);
	if (getauxval(AT_HWCAP2) & 2)    // HWCAP2_FSGSBASE: the kernel enabled the instructions
		printf(" (rdfsbase %#lx)", (unsigned long)read_fsbase_insn());
	printf("\n  fs:0x00 tcb  %#lx\n  fs:0x10 self %#lx  pthread_self() %#lx\n",
	       (unsigned long)fs_word(0), (unsigned long)fs_word(0x10),
	       (unsigned long)pthread_self());
	printf("  fs:0x28 stack_guard %#018lx\n", (unsigned long)fs_word(0x28));
	printf("  &tls_counter %p (fs%+ld) = %d\n", (void *)&tls_counter,
	       (long)((char *)&tls_counter - (char *)base), tls_counter);
	printf("  &tls_buf     %p (fs%+ld)\n", (void *)tls_buf, (long)(tls_buf - (char *)base));
	printf("  &errno       %p (fs%+ld)\n", (void *)&errno, (long)((char *)&errno - (char *)base));
	pthread_mutex_unlock(&print_lock);
	return NULL;
}

int main(void)
{
	pthread_t t[2];
	show((void *)0);
	for (long i = 0; i < 2; i++)
		pthread_create(&t[i], NULL, show, (void *)(i + 1));
	for (int i = 0; i < 2; i++)
		pthread_join(t[i], NULL);
	return 0;
}
