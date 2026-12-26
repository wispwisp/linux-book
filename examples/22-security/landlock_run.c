/* landlock_run.c - run a command in a Landlock sandbox (no privileges needed).
 *   landlock_run [-r DIR]... [-w DIR]... [-n] -- CMD [ARGS...]
 * -r DIR  allow reading and executing below DIR
 * -w DIR  allow reading and writing below DIR
 * -n      deny TCP bind() and connect() (Landlock ABI >= 4)
 * landlock_run --abi   print the Landlock ABI version and exit
 * Every other file system access handled by the ruleset is denied.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/landlock.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <unistd.h>

#define FS_READ (LANDLOCK_ACCESS_FS_EXECUTE | LANDLOCK_ACCESS_FS_READ_FILE | \
		 LANDLOCK_ACCESS_FS_READ_DIR)

static int add_path(int ruleset, const char *dir, __u64 access)
{
	// ANCHOR: rule
	struct landlock_path_beneath_attr pb = {
		.allowed_access = access,
		.parent_fd = open(dir, O_PATH | O_CLOEXEC),
	};

	if (pb.parent_fd < 0)
		return -1;
	int r = syscall(SYS_landlock_add_rule, ruleset,
			LANDLOCK_RULE_PATH_BENEATH, &pb, 0);
	close(pb.parent_fd);
	// ANCHOR_END: rule
	return r;
}

int main(int argc, char **argv)
{
	// ANCHOR: abi
	int abi = syscall(SYS_landlock_create_ruleset, NULL, 0,
			  LANDLOCK_CREATE_RULESET_VERSION);
	if (abi < 0) {
		perror("landlock is not available");
		return 1;
	}
	if (argc == 2 && strcmp(argv[1], "--abi") == 0) {
		printf("landlock ABI %d\n", abi);
		return 0;
	}
	/* All file system rights up to IOCTL_DEV (ABI 5); trim for old ABIs. */
	__u64 fs_all = (LANDLOCK_ACCESS_FS_IOCTL_DEV << 1) - 1;
	if (abi < 5)
		fs_all &= ~LANDLOCK_ACCESS_FS_IOCTL_DEV;
	if (abi < 3)
		fs_all &= ~LANDLOCK_ACCESS_FS_TRUNCATE;
	if (abi < 2)
		fs_all &= ~LANDLOCK_ACCESS_FS_REFER;
	// ANCHOR_END: abi

	int no_net = 0, i;
	for (i = 1; i < argc && strcmp(argv[i], "--") != 0; i++)
		if (strcmp(argv[i], "-n") == 0)
			no_net = 1;

	// ANCHOR: ruleset
	struct landlock_ruleset_attr attr = {
		.handled_access_fs = fs_all,
		.handled_access_net = no_net && abi >= 4 ?
			LANDLOCK_ACCESS_NET_BIND_TCP | LANDLOCK_ACCESS_NET_CONNECT_TCP : 0,
	};
	int ruleset = syscall(SYS_landlock_create_ruleset, &attr,
			      abi >= 4 ? sizeof(attr) :
			      offsetof(struct landlock_ruleset_attr, handled_access_net),
			      0);
	// ANCHOR_END: ruleset
	if (ruleset < 0) {
		perror("landlock_create_ruleset");
		return 1;
	}

	for (i = 1; i < argc && strcmp(argv[i], "--") != 0; i++) {
		if (strcmp(argv[i], "-n") == 0)
			continue;
		if (i + 1 >= argc || (strcmp(argv[i], "-r") && strcmp(argv[i], "-w"))) {
			fprintf(stderr, "usage: landlock_run [-r DIR]... [-w DIR]... "
				"[-n] -- CMD [ARGS...]\n");
			return 2;
		}
		__u64 access = argv[i][1] == 'r' ? FS_READ : fs_all;
		if (add_path(ruleset, argv[i + 1], access) != 0) {
			fprintf(stderr, "add_rule %s: %s\n", argv[i + 1], strerror(errno));
			return 1;
		}
		i++;
	}
	if (i + 1 >= argc) {
		fprintf(stderr, "no command\n");
		return 2;
	}

	// ANCHOR: enforce
	if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0) {
		perror("prctl(PR_SET_NO_NEW_PRIVS)");
		return 1;
	}
	if (syscall(SYS_landlock_restrict_self, ruleset, 0) != 0) {
		perror("landlock_restrict_self");
		return 1;
	}
	close(ruleset);
	execvp(argv[i + 1], argv + i + 1);
	// ANCHOR_END: enforce
	perror("execvp");
	return 127;
}
