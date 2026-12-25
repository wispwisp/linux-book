// /init of an initramfs: find the real root from root=, mount it and
// hand PID 1 over to its /sbin/init - what initramfs-tools and dracut do.
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

static void die(const char *what)
{
	perror(what);
	// PID 1 must never exit: stay here so the message stays on the console.
	for (;;)
		pause();
}

// Find "root=..." in /proc/cmdline.
static int root_param(char *dev, size_t len)
{
	char buf[4096];
	int fd = open("/proc/cmdline", O_RDONLY);
	ssize_t n = fd < 0 ? -1 : read(fd, buf, sizeof(buf) - 1);

	if (n <= 0)
		return -1;
	buf[n] = 0;
	for (char *t = strtok(buf, " \n"); t; t = strtok(NULL, " \n"))
		if (!strncmp(t, "root=", 5)) {
			snprintf(dev, len, "%s", t + 5);
			return 0;
		}
	return -1;
}

int main(void)
{
	char dev[256];

	// ANCHOR: early
	mkdir("/proc", 0555);
	mkdir("/sys", 0555);
	mkdir("/dev", 0755);
	if (mount("proc", "/proc", "proc", 0, NULL) ||
	    mount("sysfs", "/sys", "sysfs", 0, NULL) ||
	    mount("devtmpfs", "/dev", "devtmpfs", 0, NULL))
		die("mount");
	if (root_param(dev, sizeof(dev)))
		die("no root= on the command line");
	printf("initramfs: root device is %s\n", dev);
	// ANCHOR_END: early

	// ANCHOR: wait
	// Drivers probe asynchronously: the device node may appear later.
	struct stat st;
	for (int i = 0; stat(dev, &st) != 0; i++) {
		if (i == 50)
			die(dev);
		usleep(100 * 1000);
	}
	// ANCHOR_END: wait

	// ANCHOR: mount
	mkdir("/sysroot", 0755);
	if (mount(dev, "/sysroot", "ext4", MS_RDONLY, NULL))
		die("mount root");
	printf("initramfs: mounted %s on /sysroot\n", dev);

	// Keep the API file systems: move them under the new root.
	const char *api[] = { "/proc", "/sys", "/dev" };
	for (int i = 0; i < 3; i++) {
		char to[64];
		snprintf(to, sizeof(to), "/sysroot%s", api[i]);
		if (mount(api[i], to, NULL, MS_MOVE, NULL))
			die(to);
	}
	// ANCHOR_END: mount

	// ANCHOR: pivot
	// Make /sysroot the root: stack the old root under it and detach it.
	if (chdir("/sysroot"))
		die("chdir");
	if (syscall(SYS_pivot_root, ".", "."))
		die("pivot_root");
	if (umount2(".", MNT_DETACH))
		die("umount old root");
	if (chdir("/"))
		die("chdir /");
	printf("initramfs: switched root, exec /sbin/init\n");
	fflush(stdout);

	char *argv[] = { "/sbin/init", NULL };
	execv(argv[0], argv);
	die("execv /sbin/init");
	// ANCHOR_END: pivot
	return 1;
}
