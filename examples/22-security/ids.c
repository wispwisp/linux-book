/* ids.c - show the credentials of the current task as the kernel sees them. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/capability.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/fsuid.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <unistd.h>

#include "capnames.h"

/* Read one "Key:\tvalue" line from /proc/self/status. */
static void status_line(const char *key)
{
	char line[256];
	size_t klen = strlen(key);
	FILE *f = fopen("/proc/self/status", "r");

	if (!f)
		return;
	while (fgets(line, sizeof(line), f))
		if (strncmp(line, key, klen) == 0 && line[klen] == ':')
			printf("%-16s %s", key, line + klen + 2);
	fclose(f);
}

int main(void)
{
	uid_t ruid, euid, suid;
	gid_t rgid, egid, sgid;
	gid_t groups[64];
	int ngroups;

	// ANCHOR: uids
	getresuid(&ruid, &euid, &suid);
	getresgid(&rgid, &egid, &sgid);
	/* setfsuid() always returns the previous fsuid; -1 is never valid,
	 * so this call only reads the value and changes nothing. */
	uid_t fsuid = setfsuid(-1);
	gid_t fsgid = setfsgid(-1);
	// ANCHOR_END: uids

	printf("uid  real=%u effective=%u saved=%u fs=%u\n", ruid, euid, suid, fsuid);
	printf("gid  real=%u effective=%u saved=%u fs=%u\n", rgid, egid, sgid, fsgid);

	ngroups = getgroups(64, groups);
	printf("supplementary groups:");
	for (int i = 0; i < ngroups; i++)
		printf(" %u", groups[i]);
	printf("\n");

	// ANCHOR: capget
	struct __user_cap_header_struct hdr = {
		.version = _LINUX_CAPABILITY_VERSION_3,
		.pid = 0,	/* 0 means the calling thread */
	};
	struct __user_cap_data_struct data[2];

	if (syscall(SYS_capget, &hdr, data) != 0) {
		perror("capget");
		return 1;
	}
	/* Version 3 splits each 64-bit set into two 32-bit halves. */
	uint64_t eff = data[0].effective | (uint64_t)data[1].effective << 32;
	uint64_t prm = data[0].permitted | (uint64_t)data[1].permitted << 32;
	uint64_t inh = data[0].inheritable | (uint64_t)data[1].inheritable << 32;
	// ANCHOR_END: capget

	printf("caps effective:   "); print_caps(eff); printf("\n");
	printf("caps permitted:   "); print_caps(prm); printf("\n");
	printf("caps inheritable: "); print_caps(inh); printf("\n");

	/* The bounding and ambient sets are not returned by capget(). */
	uint64_t bnd = 0, amb = 0;
	for (int c = 0; c < 64; c++) {
		int r = prctl(PR_CAPBSET_READ, c, 0, 0, 0);
		if (r < 0)
			break;	/* EINVAL: past CAP_LAST_CAP */
		if (r == 1)
			bnd |= 1ULL << c;
		if (prctl(PR_CAP_AMBIENT, PR_CAP_AMBIENT_IS_SET, c, 0, 0) == 1)
			amb |= 1ULL << c;
	}
	printf("caps bounding:    "); print_caps(bnd); printf("\n");
	printf("caps ambient:     "); print_caps(amb); printf("\n");

	printf("securebits:      0x%x\n", prctl(PR_GET_SECUREBITS, 0, 0, 0, 0));
	printf("no_new_privs:    %d\n", prctl(PR_GET_NO_NEW_PRIVS, 0, 0, 0, 0));
	status_line("Seccomp");
	status_line("Seccomp_filters");

	/* The label of the "display" LSM (the first one with process attrs). */
	char label[256] = "";
	int fd = open("/proc/self/attr/current", O_RDONLY);
	if (fd >= 0) {
		ssize_t n = read(fd, label, sizeof(label) - 1);
		if (n > 0)
			label[n] = '\0';
		label[strcspn(label, "\n")] = '\0';
		close(fd);
		printf("lsm label:       %s\n", label);
	} else {
		printf("lsm label:       (%s)\n", strerror(errno));
	}
	return 0;
}
