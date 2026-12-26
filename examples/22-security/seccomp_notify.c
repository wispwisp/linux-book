/* seccomp_notify.c - SECCOMP_RET_USER_NOTIF: a supervisor decides for the
 * target. The target is a thread with its own filter (filters are per-task);
 * the supervisor is the main thread, which has no filter.
 *   seccomp_notify DIR
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <pthread.h>
#include <semaphore.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

static int listener = -1;
static sem_t ready;
static char base[4096];

static void *target(void *arg)
{
	(void)arg;
	struct sock_filter filter[] = {
		BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, arch)),
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AUDIT_ARCH_X86_64, 1, 0),
		BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
		BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_mkdir, 1, 0),
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_mkdirat, 0, 1),
		BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_USER_NOTIF),
		BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
	};
	struct sock_fprog prog = { .len = 8, .filter = filter };

	// ANCHOR: listener
	prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0);
	listener = syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER,
			   SECCOMP_FILTER_FLAG_NEW_LISTENER, &prog);
	// ANCHOR_END: listener
	sem_post(&ready);
	if (listener < 0)
		return NULL;

	const char *names[] = { "allowed", "denied", "faked" };
	for (int i = 0; i < 3; i++) {
		char path[4200];
		struct stat st;

		snprintf(path, sizeof(path), "%s/%s", base, names[i]);
		int r = mkdir(path, 0755);
		int err = errno;
		printf("target: mkdir(%s) = %d (%s); exists: %s\n", names[i], r,
		       r ? strerror(err) : "ok", stat(path, &st) ? "no" : "yes");
		fflush(stdout);
	}
	return NULL;
}

int main(int argc, char **argv)
{
	pthread_t t;

	snprintf(base, sizeof(base), "%s", argc > 1 ? argv[1] : "build");
	char stale[4200];
	snprintf(stale, sizeof(stale), "%s/allowed", base);
	rmdir(stale);			/* left over from an earlier run */
	sem_init(&ready, 0, 0);
	pthread_create(&t, NULL, target, NULL);
	sem_wait(&ready);
	if (listener < 0) {
		perror("seccomp(NEW_LISTENER)");
		return 1;
	}

	for (int i = 0; i < 3; i++) {
		// ANCHOR: supervisor
		struct seccomp_notif req;
		struct seccomp_notif_resp resp;

		memset(&req, 0, sizeof(req));	/* the kernel demands zeroes */
		if (ioctl(listener, SECCOMP_IOCTL_NOTIF_RECV, &req) != 0) {
			perror("NOTIF_RECV");
			return 1;
		}
		/* Same address space here; another process would read
		 * /proc/PID/mem and then re-check the id with NOTIF_ID_VALID. */
		int argi = req.data.nr == __NR_mkdirat ? 1 : 0;
		const char *path = (const char *)req.data.args[argi];
		printf("supervisor: id=%llu tid=%u nr=%d path=%s\n",
		       (unsigned long long)req.id, req.pid, req.data.nr, path);

		memset(&resp, 0, sizeof(resp));
		resp.id = req.id;
		if (strstr(path, "/allowed")) {
			/* let the kernel run the real syscall */
			resp.flags = SECCOMP_USER_NOTIF_FLAG_CONTINUE;
		} else if (strstr(path, "/denied")) {
			resp.error = -EROFS;
		} else {
			resp.val = 0;		/* pretend it worked */
		}
		if (ioctl(listener, SECCOMP_IOCTL_NOTIF_SEND, &resp) != 0)
			perror("NOTIF_SEND");
		// ANCHOR_END: supervisor
	}
	pthread_join(t, NULL);
	strcat(base, "/allowed");
	return rmdir(base) == 0 ? 0 : 1;
}
