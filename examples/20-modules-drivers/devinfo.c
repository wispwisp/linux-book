// devinfo: walk from a device special file to the device model.
// stat() gives the type and dev_t of the node; /sys/dev/{char,block}/M:m
// is a symlink to the struct device; its "subsystem" and "driver" links
// and its "uevent" file describe the device the way udev sees it.
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

// Print the last component of the target of a symlink, or "-".
static void link_base(const char *dir, const char *name)
{
	char path[PATH_MAX], target[PATH_MAX];
	ssize_t n;

	snprintf(path, sizeof(path), "%s/%s", dir, name);
	n = readlink(path, target, sizeof(target) - 1);
	if (n < 0) {
		printf("%-10s -\n", name);
		return;
	}
	target[n] = '\0';
	printf("%-10s %s\n", name, strrchr(target, '/') + 1);
}

int main(int argc, char **argv)
{
	char path[PATH_MAX], real[PATH_MAX], line[512];
	struct stat st;
	FILE *f;

	for (int i = 1; i < argc; i++) {
		if (stat(argv[i], &st) < 0) {
			perror(argv[i]);
			return 1;
		}
		if (!S_ISCHR(st.st_mode) && !S_ISBLK(st.st_mode)) {
			fprintf(stderr, "%s: not a device node\n", argv[i]);
			return 1;
		}
		// ANCHOR: lookup
		snprintf(path, sizeof(path), "/sys/dev/%s/%u:%u",
			 S_ISCHR(st.st_mode) ? "char" : "block",
			 major(st.st_rdev), minor(st.st_rdev));
		// ANCHOR_END: lookup
		printf("%s: %s %u:%u\n", argv[i], S_ISCHR(st.st_mode) ? "char" : "block",
		       major(st.st_rdev), minor(st.st_rdev));
		if (!realpath(path, real)) {
			perror(path);
			return 1;
		}
		printf("%-10s %s\n", "sysfs", real);
		link_base(real, "subsystem");
		link_base(real, "driver");
		snprintf(path, sizeof(path), "%s/uevent", real);
		f = fopen(path, "r");
		if (!f) {
			perror(path);
			return 1;
		}
		while (fgets(line, sizeof(line), f))
			printf("  uevent: %s", line);
		fclose(f);
	}
	return 0;
}
