/* caps.c - decode capability masks and try operations guarded by capabilities.
 *   caps decode HEX     print the names of the bits in a mask
 *   caps try DIR        attempt privileged operations, print the errors
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/resource.h>
#include <unistd.h>

#include "capnames.h"

static int failures;

static void report(const char *what, const char *cap, int r, int expect)
{
	int err = r < 0 ? errno : 0;

	printf("%-34s %-22s -> %s\n", what, cap, err ? strerror(err) : "ok");
	if (err != expect)
		failures++;
}

int main(int argc, char **argv)
{
	if (argc == 3 && strcmp(argv[1], "decode") == 0) {
		uint64_t mask = strtoull(argv[2], NULL, 16);

		printf("0x%016llx = ", (unsigned long long)mask);
		print_caps(mask);
		printf("\n");
		return 0;
	}
	if (argc != 3 || strcmp(argv[1], "try") != 0) {
		fprintf(stderr, "usage: caps decode HEX | caps try DIR\n");
		return 2;
	}

	/* Every call below is refused by a capable() check in the kernel
	 * when the effective set lacks the capability named next to it. */
	char path[4096];
	snprintf(path, sizeof(path), "%s/caps-file", argv[2]);
	int fd = open(path, O_CREAT | O_WRONLY | O_TRUNC, 0644);
	close(fd);

	// ANCHOR: try
	report("chown(file, 0, -1)", "CAP_CHOWN",
	       chown(path, 0, -1), EPERM);
	report("setuid(0)", "CAP_SETUID",
	       setuid(0), EPERM);
	report("setpriority(self, -5)", "CAP_SYS_NICE",
	       setpriority(PRIO_PROCESS, 0, -5), EACCES);
	report("open(/etc/shadow, O_RDONLY)", "CAP_DAC_READ_SEARCH",
	       open("/etc/shadow", O_RDONLY), EACCES);
	report("prctl(PR_CAPBSET_DROP, chown)", "CAP_SETPCAP",
	       prctl(PR_CAPBSET_DROP, 0, 0, 0, 0), EPERM);
	report("mknod(fifo)", "(none needed)",
	       mknod(strcat(path, ".fifo"), S_IFIFO | 0600, 0), 0);
	// ANCHOR_END: try

	unlink(path);
	path[strlen(path) - 5] = '\0';
	unlink(path);
	return failures ? 1 : 0;
}
