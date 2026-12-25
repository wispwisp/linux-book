// resolve.c: openat2() lets the caller restrict path resolution.
// Each line tries one RESOLVE_* flag and prints the result.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/openat2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

static int sys_openat2(int dfd, const char *path, unsigned long long resolve)
{
	struct open_how how = { .flags = O_RDONLY, .resolve = resolve };

	return syscall(SYS_openat2, dfd, path, &how, sizeof(how));
}

static void try(const char *what, int dfd, const char *path,
		unsigned long long resolve)
{
	int fd = sys_openat2(dfd, path, resolve);

	printf("%-34s %-26s -> %s\n", what, path, fd >= 0 ? "ok" : strerror(errno));
	if (fd >= 0)
		close(fd);
}

// ANCHOR: main
int main(int argc, char **argv)
{
	const char *dir = argc > 1 ? argv[1] : "build/resolve.d";
	char missing[64], self[64];
	struct stat st;
	int dfd, fd;

	mkdir(dir, 0755);
	dfd = open(dir, O_DIRECTORY | O_RDONLY);
	if (dfd < 0) {
		perror(dir);
		return 1;
	}
	unlinkat(dfd, "file", 0);
	unlinkat(dfd, "link", 0);
	fd = openat(dfd, "file", O_CREAT | O_WRONLY, 0644);
	close(fd);
	if (symlinkat("file", dfd, "link") < 0)
		perror("symlinkat");

	// RESOLVE_CACHED: succeed only if the whole walk is served by the dcache.
	snprintf(missing, sizeof(missing), "missing-%d", getpid());
	try("RESOLVE_CACHED, cold missing name", dfd, missing, RESOLVE_CACHED);
	fstatat(dfd, missing, &st, 0);	// leaves a negative dentry
	try("RESOLVE_CACHED, after one stat()", dfd, missing, RESOLVE_CACHED);
	try("RESOLVE_CACHED, existing file", dfd, "file", RESOLVE_CACHED);

	// Symlinks.
	try("no flags", dfd, "link", 0);
	try("RESOLVE_NO_SYMLINKS", dfd, "link", RESOLVE_NO_SYMLINKS);
	fd = open("/etc/hostname", O_RDONLY);
	snprintf(self, sizeof(self), "/proc/self/fd/%d", fd);
	try("no flags, magic link", AT_FDCWD, self, 0);
	try("RESOLVE_NO_MAGICLINKS", AT_FDCWD, self, RESOLVE_NO_MAGICLINKS);

	// Scoping to a directory.
	try("no flags", dfd, "../resolve.d/file", 0);
	try("RESOLVE_BENEATH", dfd, "../resolve.d/file", RESOLVE_BENEATH);
	try("RESOLVE_BENEATH, absolute", dfd, "/etc/hostname", RESOLVE_BENEATH);
	try("RESOLVE_IN_ROOT, absolute", dfd, "/etc/hostname", RESOLVE_IN_ROOT);
	try("RESOLVE_IN_ROOT, absolute", dfd, "/file", RESOLVE_IN_ROOT);
	try("RESOLVE_IN_ROOT, escape by ..", dfd, "../../../file", RESOLVE_IN_ROOT);

	// Mount points.
	try("no flags", AT_FDCWD, "/proc/self/status", 0);
	try("RESOLVE_NO_XDEV", AT_FDCWD, "/proc/self/status", RESOLVE_NO_XDEV);
	return 0;
}
// ANCHOR_END: main
