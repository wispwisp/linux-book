// sigstate: how the signal state of a process looks in /proc/<pid>/status.
#define _GNU_SOURCE
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static void handler(int sig) { (void)sig; }

/* Print the Sig* lines (and SigQ) of our own status file. */
static void show(const char *title)
{
	char line[256];
	FILE *f = fopen("/proc/self/status", "r");

	printf("--- %s\n", title);
	while (fgets(line, sizeof(line), f))
		if (!strncmp(line, "Sig", 3) || !strncmp(line, "ShdPnd", 6))
			fputs(line, stdout);
	fclose(f);
}

int main(void)
{
	struct sigaction sa = { .sa_handler = handler };
	sigset_t set;

	show("initial state");

	signal(SIGINT, SIG_IGN);            /* SigIgn bit 1 (signal 2) */
	sigaction(SIGUSR1, &sa, NULL);      /* SigCgt bit 9 (signal 10) */

	sigemptyset(&set);
	sigaddset(&set, SIGUSR2);
	sigaddset(&set, SIGTERM);
	sigprocmask(SIG_BLOCK, &set, NULL); /* SigBlk bits 11 and 14 */

	raise(SIGUSR2);                     /* tgkill(): private queue -> SigPnd */
	kill(getpid(), SIGTERM);            /* kill(): shared queue -> ShdPnd */

	show("after signal(), sigaction(), sigprocmask(), raise(), kill()");
	return 0; /* SIGTERM stays blocked: exiting with it pending is fine */
}
