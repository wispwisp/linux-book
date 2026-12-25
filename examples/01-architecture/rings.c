/* Show the privilege level of user code and what ring 3 is not allowed to do. */
#define _GNU_SOURCE
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

struct __attribute__((packed)) desc_ptr {
	uint16_t limit;
	uint64_t base;
};

static void do_cli(void) { __asm__ volatile("cli"); }
static void do_hlt(void) { __asm__ volatile("hlt"); }
static void do_in(void)
{
	unsigned char v;
	__asm__ volatile("inb $0x80, %0" : "=a"(v));
}
static void do_mov_cr3(void)
{
	unsigned long v;
	__asm__ volatile("mov %%cr3, %0" : "=r"(v));
}
static void do_kread(void)
{
	volatile unsigned long *p = (unsigned long *)0xffffffff81000000UL;
	(void)*p;
}

/* Run fn in a child process and report how the child ended. */
static void try(const char *what, void (*fn)(void))
{
	pid_t pid = fork();
	int st;

	if (pid == 0) {
		fn();
		_exit(0);
	}
	waitpid(pid, &st, 0);
	if (WIFSIGNALED(st))
		printf("%-28s -> killed by SIG%s\n", what, sigabbrev_np(WTERMSIG(st)));
	else
		printf("%-28s -> exited %d\n", what, WEXITSTATUS(st));
}

int main(void)
{
	// ANCHOR: selectors
	unsigned short cs, ss;
	struct desc_ptr gdt, idt;

	__asm__ volatile("mov %%cs, %0" : "=r"(cs));
	__asm__ volatile("mov %%ss, %0" : "=r"(ss));
	printf("cs = 0x%04x: GDT index %d, RPL %d\n", cs, cs >> 3, cs & 3);
	printf("ss = 0x%04x: GDT index %d, RPL %d\n", ss, ss >> 3, ss & 3);
	printf("CPL (low two bits of cs) = %d\n", cs & 3);

	/* With UMIP these trap (#GP), and the kernel emulates them with dummy values. */
	__asm__ volatile("sgdt %0" : "=m"(gdt));
	__asm__ volatile("sidt %0" : "=m"(idt));
	printf("sgdt: base 0x%016lx limit %u\n", (unsigned long)gdt.base, gdt.limit);
	printf("sidt: base 0x%016lx limit %u\n", (unsigned long)idt.base, idt.limit);
	// ANCHOR_END: selectors

	fflush(stdout);
	// ANCHOR: tries
	try("cli", do_cli);
	try("hlt", do_hlt);
	try("inb $0x80", do_in);
	try("mov %cr3, %rax", do_mov_cr3);
	try("read 0xffffffff81000000", do_kread);
	// ANCHOR_END: tries
	return 0;
}
