/* pmq: a POSIX message queue - priorities, the mqueue file and poll().
 */
#include <fcntl.h>
#include <mqueue.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static void cat_queue_file(const char *name)
{
	char path[80], buf[256];
	snprintf(path, sizeof(path), "/dev/mqueue%s", name);
	FILE *f = fopen(path, "r");
	if (f && fgets(buf, sizeof(buf), f))
		printf("%s: %s", path, buf);
	if (f)
		fclose(f);
}

int main(void)
{
	char name[64];
	snprintf(name, sizeof(name), "/ipc-demo-%d", getpid());

	// ANCHOR: use
	struct mq_attr attr = { .mq_maxmsg = 8, .mq_msgsize = 64 };
	mqd_t q = mq_open(name, O_RDWR | O_CREAT | O_EXCL | O_NONBLOCK, 0600, &attr);
	if (q == (mqd_t)-1) {
		perror("mq_open");
		return 1;
	}
	struct { const char *text; unsigned prio; } in[] = {
		{ "log line", 1 }, { "alarm A", 5 }, { "status", 3 }, { "alarm B", 5 },
	};
	for (int i = 0; i < 4; i++)
		mq_send(q, in[i].text, strlen(in[i].text) + 1, in[i].prio);

	cat_queue_file(name);
	struct pollfd p = { .fd = q, .events = POLLIN };
	int ready = poll(&p, 1, 0);
	printf("poll(): %d, revents=%#x (POLLIN=%#x)\n", ready, p.revents, POLLIN);

	char buf[64];
	unsigned prio;
	while (mq_receive(q, buf, sizeof(buf), &prio) > 0)
		printf("prio %u: %s\n", prio, buf);
	// ANCHOR_END: use
	mq_close(q);
	mq_unlink(name);
	return 0;
}
