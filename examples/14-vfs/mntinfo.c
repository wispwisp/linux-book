// mntinfo.c: the mount tree through listmount(2), statmount(2) and statx(2).
// Without arguments lists all mounts; with paths shows which mount holds each.
#define _GNU_SOURCE
#include <fcntl.h>
#include <linux/mount.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#define SM_MASK (STATMOUNT_SB_BASIC | STATMOUNT_MNT_BASIC | STATMOUNT_MNT_ROOT | \
		 STATMOUNT_MNT_POINT | STATMOUNT_FS_TYPE)

static struct statmount *sm;

// Ask the kernel about one mount by its unique 64-bit ID.
static int get_statmount(uint64_t id)
{
	struct mnt_id_req req = {
		.size = MNT_ID_REQ_SIZE_VER0,
		.mnt_id = id,
		.param = SM_MASK,
	};

	return syscall(SYS_statmount, &req, sm, 65536, 0);
}

static const char *propagation(uint64_t p)
{
	if (p & MS_SHARED)
		return "shared";
	if (p & MS_SLAVE)
		return "slave";
	if (p & MS_UNBINDABLE)
		return "unbindable";
	return "private";
}

static void show(uint64_t id)
{
	if (get_statmount(id) < 0) {
		perror("statmount");
		return;
	}
	printf("%-5u %-5u %3u:%-4u %-8s %-8s %-10s %s\n",
	       sm->mnt_id_old, sm->mnt_parent_id_old, sm->sb_dev_major,
	       sm->sb_dev_minor, sm->str + sm->fs_type, propagation(sm->mnt_propagation),
	       sm->mnt_attr & MOUNT_ATTR_RDONLY ? "ro" : "rw", sm->str + sm->mnt_point);
}

// ANCHOR: main
int main(int argc, char **argv)
{
	uint64_t ids[512];
	struct mnt_id_req req = {
		.size = MNT_ID_REQ_SIZE_VER0,
		.mnt_id = LSMT_ROOT,
	};
	struct statx stx;
	long n;

	sm = malloc(65536);
	printf("%-5s %-5s %-8s %-8s %-8s %-10s %s\n", "id", "par", "dev", "type",
	       "propag", "mnt_flags", "mount point");
	if (argc == 1) {
		// listmount(): unique IDs of all mounts below the root, in ID order.
		n = syscall(SYS_listmount, &req, ids, 512, 0);
		if (n < 0) {
			perror("listmount");
			return 1;
		}
		for (long i = 0; i < n; i++)
			show(ids[i]);
		return 0;
	}
	// statx() tells which mount a path is on; statmount() describes it.
	for (int i = 1; i < argc; i++) {
		if (statx(AT_FDCWD, argv[i], 0, STATX_MNT_ID_UNIQUE, &stx) < 0) {
			perror(argv[i]);
			continue;
		}
		printf("%s:\n", argv[i]);
		show(stx.stx_mnt_id);
	}
	return 0;
}
// ANCHOR_END: main
