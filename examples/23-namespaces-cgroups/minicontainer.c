/*
 * minicontainer.c - a container from namespaces, a cgroup, pivot_root,
 * a reduced capability bounding set and a seccomp filter.
 *
 * Needs root on a host with cgroup v2 mounted at /sys/fs/cgroup.
 *
 * Usage: minicontainer [-m mem_bytes] [-p pids_max] [-c cpu_percent]
 *                      [-n] [-h hostname] rootfs cmd [args...]
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/audit.h>
#include <linux/capability.h>
#include <linux/filter.h>
#include <linux/sched.h>
#include <linux/seccomp.h>
#include <sched.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#define CGROOT "/sys/fs/cgroup"

struct config {
	const char *mem, *pids;	/* memory.max and pids.max values */
	int cpu_percent;	/* cpu.max quota as a share of one CPU */
	int newnet;		/* create a network namespace */
	const char *hostname;
	const char *rootfs;
	char **argv;
};

static void die(const char *what)
{
	fprintf(stderr, "minicontainer: %s: %s\n", what, strerror(errno));
	exit(1);
}

static void write_file(const char *dir, const char *name, const char *val)
{
	char path[512];
	int fd;

	snprintf(path, sizeof(path), "%s/%s", dir, name);
	fd = open(path, O_WRONLY);
	if (fd < 0 || write(fd, val, strlen(val)) < 0)
		die(path);
	close(fd);
}

// ANCHOR: cgroup
/* Create /sys/fs/cgroup/minict.<pid>, set limits, return an O_PATH fd. */
static int setup_cgroup(const struct config *c, char *dir, size_t len)
{
	int fd;

	snprintf(dir, len, CGROOT "/minict.%d", getpid());
	if (mkdir(dir, 0755) < 0)
		die(dir);
	if (c->mem) {
		write_file(dir, "memory.max", c->mem);
		write_file(dir, "memory.swap.max", "0");
	}
	if (c->pids)
		write_file(dir, "pids.max", c->pids);
	if (c->cpu_percent) {
		char buf[64];

		/* quota and period in microseconds */
		snprintf(buf, sizeof(buf), "%d 100000", c->cpu_percent * 1000);
		write_file(dir, "cpu.max", buf);
	}
	fd = open(dir, O_PATH | O_DIRECTORY | O_CLOEXEC);
	if (fd < 0)
		die(dir);
	return fd;
}
// ANCHOR_END: cgroup

/* Bind-mount a host device node into the new /dev. */
static void bind_dev(const char *name)
{
	char src[64], dst[64];
	int fd;

	snprintf(src, sizeof(src), "/dev/%s", name);
	snprintf(dst, sizeof(dst), "dev/%s", name);
	fd = open(dst, O_CREAT | O_WRONLY | O_CLOEXEC, 0666);
	if (fd < 0)
		die(dst);
	close(fd);
	if (mount(src, dst, NULL, MS_BIND, NULL) < 0)
		die(dst);
}

// ANCHOR: rootfs
static void setup_mounts(const struct config *c)
{
	/* 1. No mount event may propagate back to the host. */
	if (mount(NULL, "/", NULL, MS_REC | MS_PRIVATE, NULL) < 0)
		die("make-rprivate /");
	/* 2. pivot_root needs new_root to be a mount point. */
	if (mount(c->rootfs, c->rootfs, NULL, MS_BIND | MS_REC, NULL) < 0)
		die("bind rootfs");
	if (chdir(c->rootfs) < 0)
		die("chdir rootfs");
	/* 3. Kernel file systems for the new world. */
	if (mount("proc", "proc", "proc", MS_NOSUID | MS_NODEV | MS_NOEXEC,
		  NULL) < 0)
		die("mount proc");
	if (mount("sysfs", "sys", "sysfs", MS_RDONLY | MS_NOSUID | MS_NODEV |
		  MS_NOEXEC, NULL) < 0)
		die("mount sysfs");
	if (mount("cgroup2", "sys/fs/cgroup", "cgroup2", MS_NOSUID | MS_NODEV |
		  MS_NOEXEC, NULL) < 0)
		die("mount cgroup2");
	if (mount("tmpfs", "dev", "tmpfs", MS_NOSUID, "mode=755,size=64k") < 0)
		die("mount dev");
	bind_dev("null");
	bind_dev("zero");
	bind_dev("urandom");
	/* 4. Swap the roots and detach the old one. */
	if (mkdir(".oldroot", 0700) < 0 && errno != EEXIST)
		die("mkdir .oldroot");
	if (syscall(SYS_pivot_root, ".", ".oldroot") < 0)
		die("pivot_root");
	if (chdir("/") < 0)
		die("chdir /");
	if (umount2("/.oldroot", MNT_DETACH) < 0)
		die("umount old root");
	rmdir("/.oldroot");
}
// ANCHOR_END: rootfs

// ANCHOR: caps
/* Keep the capabilities Docker gives a container by default. */
static void drop_caps(void)
{
	static const int keep[] = {
		CAP_CHOWN, CAP_DAC_OVERRIDE, CAP_FSETID, CAP_FOWNER, CAP_MKNOD,
		CAP_NET_RAW, CAP_SETGID, CAP_SETUID, CAP_SETFCAP, CAP_SETPCAP,
		CAP_NET_BIND_SERVICE, CAP_SYS_CHROOT, CAP_KILL, CAP_AUDIT_WRITE,
	};

	for (int cap = 0; prctl(PR_CAPBSET_READ, cap) >= 0; cap++) {
		int kept = 0;

		for (size_t i = 0; i < sizeof(keep) / sizeof(keep[0]); i++)
			kept |= keep[i] == cap;
		if (!kept && prctl(PR_CAPBSET_DROP, cap) < 0)
			die("PR_CAPBSET_DROP");
	}
	/*
	 * For uid 0, execve() computes pP' = (pI & fI) | (fP & bounding)
	 * with fI and fP full: clear the inheritable and ambient sets so
	 * that the bounding set alone decides what survives exec.
	 */
	struct __user_cap_header_struct hdr = { _LINUX_CAPABILITY_VERSION_3, 0 };
	struct __user_cap_data_struct data[2];

	if (syscall(SYS_capget, &hdr, data) < 0)
		die("capget");
	data[0].inheritable = data[1].inheritable = 0;
	if (syscall(SYS_capset, &hdr, data) < 0)
		die("capset");
	if (prctl(PR_CAP_AMBIENT, PR_CAP_AMBIENT_CLEAR_ALL, 0, 0, 0) < 0)
		die("PR_CAP_AMBIENT_CLEAR_ALL");
}
// ANCHOR_END: caps

// ANCHOR: seccomp
#define DENY(nr) \
	BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, (nr), 0, 1), \
	BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM)

/* Every namespace flag clone() can carry (CLONE_NEWTIME cannot). */
#define NS_FLAGS (CLONE_NEWNS | CLONE_NEWUTS | CLONE_NEWIPC | CLONE_NEWUSER | \
		  CLONE_NEWPID | CLONE_NEWNET | CLONE_NEWCGROUP)

static void install_seccomp(void)
{
	struct sock_filter filter[] = {
		/* Kill a process that uses another syscall ABI. */
		BPF_STMT(BPF_LD | BPF_W | BPF_ABS,
			 offsetof(struct seccomp_data, arch)),
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AUDIT_ARCH_X86_64, 1, 0),
		BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
		BPF_STMT(BPF_LD | BPF_W | BPF_ABS,
			 offsetof(struct seccomp_data, nr)),
		/* x32 syscalls have bit 30 set: refuse them all. */
		BPF_JUMP(BPF_JMP | BPF_JGE | BPF_K, 0x40000000, 0, 1),
		BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM),
		DENY(__NR_unshare), DENY(__NR_setns),
		DENY(__NR_kexec_load), DENY(__NR_kexec_file_load),
		DENY(__NR_init_module), DENY(__NR_finit_module),
		DENY(__NR_delete_module), DENY(__NR_bpf),
		DENY(__NR_perf_event_open), DENY(__NR_open_by_handle_at),
		DENY(__NR_keyctl), DENY(__NR_add_key), DENY(__NR_request_key),
		/*
		 * clone3() passes its flags in memory, which BPF cannot read:
		 * report it as missing, and glibc falls back to clone().
		 */
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_clone3, 0, 1),
		BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | ENOSYS),
		/* clone() is allowed, but not with CLONE_NEW* flags. */
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_clone, 0, 3),
		BPF_STMT(BPF_LD | BPF_W | BPF_ABS,
			 offsetof(struct seccomp_data, args[0])),
		BPF_JUMP(BPF_JMP | BPF_JSET | BPF_K, NS_FLAGS, 0, 1),
		BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM),
		BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
	};
	struct sock_fprog prog = {
		.len = sizeof(filter) / sizeof(filter[0]),
		.filter = filter,
	};

	if (syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER, 0, &prog) < 0)
		die("seccomp");
}
// ANCHOR_END: seccomp

// ANCHOR: child
/* Runs as PID 1 of the new PID namespace, already in the cgroup. */
static int container_init(const struct config *c)
{
	if (sethostname(c->hostname, strlen(c->hostname)) < 0)
		die("sethostname");
	setup_mounts(c);
	drop_caps();
	install_seccomp();
	execvp(c->argv[0], c->argv);
	die(c->argv[0]);
	return 1;
}

static pid_t spawn(const struct config *c, int cgfd)
{
	struct clone_args args = {
		.flags = CLONE_NEWNS | CLONE_NEWPID | CLONE_NEWUTS |
			 CLONE_NEWIPC | CLONE_NEWCGROUP | CLONE_INTO_CGROUP |
			 (c->newnet ? CLONE_NEWNET : 0),
		.exit_signal = SIGCHLD,
		.cgroup = cgfd,
	};
	pid_t pid = syscall(SYS_clone3, &args, sizeof(args));

	if (pid == 0)
		exit(container_init(c));	/* child */
	return pid;
}
// ANCHOR_END: child

static void show(const char *dir, const char *name)
{
	char path[512], buf[256];
	FILE *f;

	snprintf(path, sizeof(path), "%s/%s", dir, name);
	f = fopen(path, "r");
	if (!f)
		return;
	while (fgets(buf, sizeof(buf), f))
		if (strcmp(name, "memory.events") || strstr(buf, "oom"))
			fprintf(stderr, "  %s: %s", name, buf);
	fclose(f);
}

int main(int argc, char *argv[])
{
	struct config c = { .hostname = "minict" };
	char dir[256];
	int opt, status, cgfd;
	pid_t pid;

	while ((opt = getopt(argc, argv, "+m:p:c:nh:")) != -1) {
		switch (opt) {
		case 'm': c.mem = optarg; break;
		case 'p': c.pids = optarg; break;
		case 'c': c.cpu_percent = atoi(optarg); break;
		case 'n': c.newnet = 1; break;
		case 'h': c.hostname = optarg; break;
		default: goto usage;
		}
	}
	if (argc - optind < 2)
		goto usage;
	c.rootfs = argv[optind];
	c.argv = &argv[optind + 1];

	cgfd = setup_cgroup(&c, dir, sizeof(dir));
	pid = spawn(&c, cgfd);
	if (pid < 0) {
		int err = errno;

		rmdir(dir);
		errno = err;
		die("clone3");
	}
	close(cgfd);
	fprintf(stderr, "minicontainer: pid %d, cgroup %s\n", pid, dir);

	if (waitpid(pid, &status, 0) < 0)
		die("waitpid");
	fprintf(stderr, "minicontainer: exited, ");
	if (WIFEXITED(status))
		fprintf(stderr, "status %d\n", WEXITSTATUS(status));
	else
		fprintf(stderr, "signal %d\n", WTERMSIG(status));
	show(dir, "memory.peak");
	show(dir, "memory.events");
	show(dir, "pids.peak");
	rmdir(dir);
	return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);

usage:
	fprintf(stderr, "usage: %s [-m mem] [-p pids] [-c cpu%%] [-n] [-h host] "
		"rootfs cmd [args...]\n", argv[0]);
	return 2;
}
