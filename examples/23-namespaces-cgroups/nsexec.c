/*
 * nsexec.c - run a command in new namespaces created by clone(2).
 *
 * A small relative of unshare(1) that shows the order of operations:
 *   1. the parent calls clone() with CLONE_NEW* flags;
 *   2. the child blocks on a pipe until the parent has written
 *      uid_map/gid_map (needed for a user namespace);
 *   3. the child sets the hostname, mounts a fresh /proc if asked,
 *      and execs the command.
 *
 * Usage: nsexec [-U] [-m] [-p] [-u] [-i] [-n] [-C] [-P] [-h name]
 *               [--] cmd [args...]
 *
 * There is no -T (CLONE_NEWTIME): in clone(2) its bit lies inside
 * CSIGNAL, the byte that carries the exit signal; use unshare(1).
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/wait.h>
#include <unistd.h>

#define STACK_SIZE (1024 * 1024)

struct config {
	int flags;		/* CLONE_NEW* flags */
	int mount_proc;		/* mount a new /proc in the child */
	const char *hostname;	/* new hostname, needs CLONE_NEWUTS */
	char **argv;		/* command to run */
	int sync[2];		/* parent -> child: "maps are written" */
};

static void die(const char *what)
{
	perror(what);
	exit(1);
}

/* Write a string to a /proc file of the child. */
static void write_file(pid_t pid, const char *name, const char *text)
{
	char path[64];
	int fd;

	snprintf(path, sizeof(path), "/proc/%d/%s", pid, name);
	fd = open(path, O_WRONLY);
	if (fd < 0 || write(fd, text, strlen(text)) < 0)
		die(path);
	close(fd);
}

// ANCHOR: child
static int child(void *arg)
{
	struct config *c = arg;
	char ch;

	/* Wait until the parent has set up the id mappings. */
	close(c->sync[1]);
	if (read(c->sync[0], &ch, 1) < 0)
		die("read");
	close(c->sync[0]);

	if (c->hostname && sethostname(c->hostname, strlen(c->hostname)) < 0)
		die("sethostname");
	if (c->mount_proc) {
		/* Stop mount events from leaking back to the parent namespace. */
		if (mount(NULL, "/", NULL, MS_REC | MS_PRIVATE, NULL) < 0)
			die("mount --make-rprivate /");
		if (mount("proc", "/proc", "proc", MS_NOSUID | MS_NODEV | MS_NOEXEC,
			  NULL) < 0)
			die("mount proc");
	}
	execvp(c->argv[0], c->argv);
	die("execvp");
	return 1;
}
// ANCHOR_END: child

int main(int argc, char *argv[])
{
	struct config c = { 0 };
	char *stack;
	pid_t pid;
	int opt, status;

	while ((opt = getopt(argc, argv, "+UmpuinCPh:")) != -1) {
		switch (opt) {
		case 'U': c.flags |= CLONE_NEWUSER; break;
		case 'm': c.flags |= CLONE_NEWNS; break;
		case 'p': c.flags |= CLONE_NEWPID; break;
		case 'u': c.flags |= CLONE_NEWUTS; break;
		case 'i': c.flags |= CLONE_NEWIPC; break;
		case 'n': c.flags |= CLONE_NEWNET; break;
		case 'C': c.flags |= CLONE_NEWCGROUP; break;
		case 'P': c.mount_proc = 1; c.flags |= CLONE_NEWNS; break;
		case 'h': c.hostname = optarg; c.flags |= CLONE_NEWUTS; break;
		default:
			fprintf(stderr, "usage: %s [-UmpuinCP] [-h name] cmd...\n",
				argv[0]);
			return 2;
		}
	}
	if (optind >= argc) {
		fprintf(stderr, "usage: %s [-UmpuinCP] [-h name] cmd...\n", argv[0]);
		return 2;
	}
	c.argv = &argv[optind];
	if (pipe(c.sync) < 0)
		die("pipe");

	// ANCHOR: clone
	stack = malloc(STACK_SIZE);
	if (!stack)
		die("malloc");
	/* The stack grows down on x86-64: pass its top. */
	pid = clone(child, stack + STACK_SIZE, c.flags | SIGCHLD, &c);
	if (pid < 0)
		die("clone");

	if (c.flags & CLONE_NEWUSER) {
		char map[64];

		/* Map our own uid/gid to 0 inside: allowed without privilege. */
		snprintf(map, sizeof(map), "0 %d 1\n", getuid());
		write_file(pid, "uid_map", map);
		write_file(pid, "setgroups", "deny");
		snprintf(map, sizeof(map), "0 %d 1\n", getgid());
		write_file(pid, "gid_map", map);
	}
	/* Release the child. */
	close(c.sync[0]);
	close(c.sync[1]);
	// ANCHOR_END: clone

	if (waitpid(pid, &status, 0) < 0)
		die("waitpid");
	return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}
