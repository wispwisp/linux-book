/* sysvmsg: a System V message queue - typed messages and selective receive.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ipc.h>
#include <sys/msg.h>

struct msg {
	long mtype;	/* must be > 0 */
	char mtext[64];
};

static void send(int id, long type, const char *text)
{
	struct msg m = { .mtype = type };
	strncpy(m.mtext, text, sizeof(m.mtext) - 1);
	if (msgsnd(id, &m, strlen(m.mtext) + 1, 0) < 0)
		perror("msgsnd");
}

static void recv(int id, long type, size_t size)
{
	struct msg m;
	ssize_t n = msgrcv(id, &m, size, type, IPC_NOWAIT);
	if (n < 0)
		printf("msgrcv(type=%3ld, size=%2zu): %s\n", type, size, strerror(errno));
	else
		printf("msgrcv(type=%3ld, size=%2zu): type=%ld \"%s\"\n", type, size,
		       m.mtype, m.mtext);
}

int main(void)
{
	int id = msgget(IPC_PRIVATE, 0600);
	if (id < 0) {
		perror("msgget");
		return 1;
	}
	// ANCHOR: use
	send(id, 3, "low priority job");
	send(id, 1, "urgent job A");
	send(id, 2, "normal job");
	send(id, 1, "urgent job B");

	struct msqid_ds ds;
	msgctl(id, IPC_STAT, &ds);
	printf("queue: %lu messages, %lu bytes (limit %lu)\n",
	       (unsigned long)ds.msg_qnum, (unsigned long)ds.__msg_cbytes,
	       (unsigned long)ds.msg_qbytes);

	recv(id, 2, 64);	/* exactly type 2 */
	recv(id, -2, 64);	/* the lowest type <= 2 */
	recv(id, 0, 64);	/* the first message, whatever its type */
	recv(id, 0, 4);		/* too small a buffer, no MSG_NOERROR */
	recv(id, 0, 64);
	recv(id, 0, 64);	/* empty queue with IPC_NOWAIT */
	// ANCHOR_END: use
	msgctl(id, IPC_RMID, NULL);
	return 0;
}
