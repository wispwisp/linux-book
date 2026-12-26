/*
 * nsinfo.c - show the namespaces of a process through nsfs.
 *
 * For every entry of /proc/<pid>/ns the program prints the nsfs inode
 * number, the 64-bit namespace id (NS_GET_ID), the type (NS_GET_NSTYPE)
 * and the inode of the owning user namespace (NS_GET_USERNS). At the end
 * it asks listns(2) (Linux 6.19+) for the ids of all namespaces the
 * caller may see.
 *
 * Usage: nsinfo [pid]
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/nsfs.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#ifndef __NR_listns
#define __NR_listns 470
#endif

static const char *names[] = {
	"user", "mnt", "pid", "pid_for_children", "net", "uts", "ipc",
	"cgroup", "time", "time_for_children",
};

static const char *type_name(int type)
{
	switch (type) {
	case CLONE_NEWUSER:   return "CLONE_NEWUSER";
	case CLONE_NEWNS:     return "CLONE_NEWNS";
	case CLONE_NEWPID:    return "CLONE_NEWPID";
	case CLONE_NEWNET:    return "CLONE_NEWNET";
	case CLONE_NEWUTS:    return "CLONE_NEWUTS";
	case CLONE_NEWIPC:    return "CLONE_NEWIPC";
	case CLONE_NEWCGROUP: return "CLONE_NEWCGROUP";
	case CLONE_NEWTIME:   return "CLONE_NEWTIME";
	}
	return "?";
}

/* Print the inode of the namespace behind fd, or the error. */
static void print_owner(int fd, unsigned long req, const char *what)
{
	struct stat st;
	int ofd = ioctl(fd, req);

	if (ofd < 0) {
		printf(" %s %s", what, strerrorname_np(errno));
		return;
	}
	fstat(ofd, &st);
	printf(" %s %lu", what, (unsigned long)st.st_ino);
	close(ofd);
}

int main(int argc, char *argv[])
{
	const char *pid = argc > 1 ? argv[1] : "self";
	char path[64];

	printf("%-17s %-10s %-5s %-15s %s\n", "ns", "inode", "id", "type", "links");

	// ANCHOR: loop
	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		struct stat st;
		uint64_t id = 0;
		int fd, type;

		snprintf(path, sizeof(path), "/proc/%s/ns/%s", pid, names[i]);
		fd = open(path, O_RDONLY);
		if (fd < 0) {
			printf("%-18s %s\n", names[i], strerror(errno));
			continue;
		}
		fstat(fd, &st);
		type = ioctl(fd, NS_GET_NSTYPE);
		if (ioctl(fd, NS_GET_ID, &id) < 0)
			id = 0;
		printf("%-17s %-10lu %-5llu %-15s", names[i],
		       (unsigned long)st.st_ino, (unsigned long long)id,
		       type_name(type));
		print_owner(fd, NS_GET_USERNS, "owner");
		if (type == CLONE_NEWUSER) {
			uid_t uid;

			if (ioctl(fd, NS_GET_OWNER_UID, &uid) == 0)
				printf(" uid %u", (unsigned)uid);
		}
		if (type == CLONE_NEWUSER || type == CLONE_NEWPID)
			print_owner(fd, NS_GET_PARENT, "parent");
		putchar('\n');
		close(fd);
	}
	// ANCHOR_END: loop

	/* listns(2): no wrapper in glibc yet. */
	struct ns_id_req req = { .size = NS_ID_REQ_SIZE_VER0 };
	uint64_t ids[64];
	long n = syscall(__NR_listns, &req, ids, 64, 0);

	if (n < 0) {
		printf("listns: %s\n", strerrorname_np(errno));
		return 0;
	}
	printf("listns: %ld ids:", n);
	for (long i = 0; i < n; i++)
		printf(" %llu", (unsigned long long)ids[i]);
	putchar('\n');
	return 0;
}
