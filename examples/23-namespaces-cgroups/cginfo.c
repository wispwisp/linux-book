/*
 * cginfo.c - find the cgroup v2 of a process and print its key files.
 *
 * Steps: read "0::<path>" from /proc/<pid>/cgroup, find where cgroup2
 * is mounted in /proc/self/mountinfo, then read interface files in
 * <mountpoint><path>.
 *
 * Usage: cginfo [pid]
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *files[] = {
	"cgroup.type", "cgroup.controllers", "cgroup.subtree_control",
	"cgroup.events", "cpu.weight", "cpu.max", "memory.current",
	"memory.high", "memory.max", "pids.current", "pids.max",
};

/* Return the path of the process in the unified hierarchy. */
static char *cgroup_path(const char *pid)
{
	char name[64], *line = NULL, *res = NULL;
	size_t n = 0;
	FILE *f;

	snprintf(name, sizeof(name), "/proc/%s/cgroup", pid);
	f = fopen(name, "r");
	if (!f) {
		perror(name);
		exit(1);
	}
	while (getline(&line, &n, f) > 0) {
		/* v2 line: hierarchy id 0, empty controller list. */
		if (strncmp(line, "0::", 3) == 0) {
			line[strcspn(line, "\n")] = '\0';
			res = strdup(line + 3);
		}
	}
	free(line);
	fclose(f);
	return res;
}

/* Return the mount point of cgroup2 visible to us. */
static char *cgroup2_mount(void)
{
	char *line = NULL, *res = NULL;
	size_t n = 0;
	FILE *f = fopen("/proc/self/mountinfo", "r");

	if (!f)
		return NULL;
	while (!res && getline(&line, &n, f) > 0) {
		char mnt[4096], fstype[64];
		char *sep = strstr(line, " - ");

		/* Field 5 is the mount point, the first field after " - " is
		 * the file system type. */
		if (!sep || sscanf(line, "%*s %*s %*s %*s %4095s", mnt) != 1 ||
		    sscanf(sep + 3, "%63s", fstype) != 1)
			continue;
		if (strcmp(fstype, "cgroup2") == 0)
			res = strdup(mnt);
	}
	free(line);
	fclose(f);
	return res;
}

int main(int argc, char *argv[])
{
	const char *pid = argc > 1 ? argv[1] : "self";
	char *path = cgroup_path(pid), *mnt = cgroup2_mount();
	char dir[8192];

	if (!path || !mnt) {
		fprintf(stderr, "no cgroup v2 hierarchy found\n");
		return 1;
	}
	snprintf(dir, sizeof(dir), "%s%s", mnt, strcmp(path, "/") ? path : "");
	printf("%-24s %s\n", "cgroup (in our ns)", path);
	printf("%-24s %s\n", "directory", dir);

	for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
		char name[8300], buf[512];
		FILE *f;

		snprintf(name, sizeof(name), "%s/%s", dir, files[i]);
		f = fopen(name, "r");
		if (!f)
			continue;	/* controller not enabled here */
		/* Join multi-line files into one line. */
		printf("%-24s", files[i]);
		while (fgets(buf, sizeof(buf), f)) {
			buf[strcspn(buf, "\n")] = '\0';
			printf(" %s", buf);
		}
		putchar('\n');
		fclose(f);
	}
	return 0;
}
