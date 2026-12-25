// A tiny PID 1 for an initramfs: shows what the kernel hands to init.
// Build: static, no dynamic loader needed inside the initramfs.
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static void cat(const char *path)
{
	char buf[4096];
	FILE *f = fopen(path, "r");

	if (!f) {
		printf("  %s: %s\n", path, strerror(errno));
		return;
	}
	while (fgets(buf, sizeof(buf), f))
		printf("  %s", buf);
	fclose(f);
}

int main(int argc, char *argv[], char *envp[])
{
	// ANCHOR: args
	printf("init: pid=%d ppid=%d\n", getpid(), getppid());
	for (int i = 0; i < argc; i++)
		printf("init: argv[%d] = \"%s\"\n", i, argv[i]);
	for (char **e = envp; *e; e++)
		printf("init: env  \"%s\"\n", *e);
	// ANCHOR_END: args

	// ANCHOR: mounts
	// The kernel mounts nothing for us except rootfs: do it ourselves.
	// An initramfs may have mounted them already and moved them to us.
	mkdir("/proc", 0555);
	mkdir("/sys", 0555);
	if (access("/proc/self", F_OK) && mount("proc", "/proc", "proc", 0, NULL))
		perror("mount /proc");
	if (access("/sys/kernel", F_OK) && mount("sysfs", "/sys", "sysfs", 0, NULL))
		perror("mount /sys");
	printf("init: /proc/cmdline:\n");
	cat("/proc/cmdline");
	printf("init: /proc/self/mountinfo:\n");
	cat("/proc/self/mountinfo");
	printf("init: /proc/2/comm:\n");
	cat("/proc/2/comm");
	// ANCHOR_END: mounts

	// ANCHOR: unkillable
	// A child tries to kill PID 1 with SIGTERM and SIGKILL.
	pid_t c = fork();
	if (c == 0) {
		printf("child: kill(1, SIGTERM) = %d\n", kill(1, SIGTERM));
		printf("child: kill(1, SIGKILL) = %d\n", kill(1, SIGKILL));
		_exit(0);
	}
	waitpid(c, NULL, 0);
	printf("init: still alive after SIGTERM and SIGKILL\n");
	// ANCHOR_END: unkillable

	// ANCHOR: orphan
	// A child forks a grandchild and exits: the orphan is reparented to us.
	c = fork();
	if (c == 0) {
		if (fork() == 0) {
			sleep(1);
			printf("orphan: pid=%d ppid=%d\n", getpid(), getppid());
			_exit(7);
		}
		_exit(0);
	}
	waitpid(c, NULL, 0);
	int st;
	pid_t w;
	while ((w = wait(&st)) > 0)
		printf("init: reaped orphan pid=%d status=%d\n", w, WEXITSTATUS(st));
	// ANCHOR_END: orphan

	// ANCHOR: end
	// Returning from main() would kill PID 1 and panic the kernel.
	if (argc > 1 && strcmp(argv[1], "exit") == 0) {
		printf("init: exiting on purpose\n");
		return 3;
	}
	printf("init: powering off\n");
	sync();
	reboot(RB_POWER_OFF);
	// ANCHOR_END: end
	return 0;
}
