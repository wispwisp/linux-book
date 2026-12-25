/* efd: eventfd counter semantics, with and without EFD_SEMAPHORE.
 */
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <sys/eventfd.h>
#include <unistd.h>

static void add(int fd, uint64_t v)
{
	if (write(fd, &v, sizeof(v)) != sizeof(v))
		perror("write");
}

static void take(int fd)
{
	uint64_t v;
	if (read(fd, &v, sizeof(v)) == sizeof(v))
		printf("  read -> %" PRIu64 "\n", v);
	else
		printf("  read -> %s\n", strerror(errno));
}

static void fdinfo(int fd)
{
	char path[64], line[128];
	snprintf(path, sizeof(path), "/proc/self/fdinfo/%d", fd);
	FILE *f = fopen(path, "r");
	while (f && fgets(line, sizeof(line), f))
		if (strncmp(line, "eventfd", 7) == 0)
			printf("  %s", line);
	if (f)
		fclose(f);
}

int main(void)
{
	// ANCHOR: use
	int fd = eventfd(0, EFD_NONBLOCK);
	printf("counter mode: write 3, write 4\n");
	add(fd, 3);
	add(fd, 4);
	fdinfo(fd);
	take(fd);	/* returns the sum and resets the counter */
	take(fd);	/* counter is 0: EAGAIN */

	int sfd = eventfd(0, EFD_NONBLOCK | EFD_SEMAPHORE);
	printf("semaphore mode: write 3\n");
	add(sfd, 3);
	take(sfd);	/* each read takes 1 */
	take(sfd);
	take(sfd);
	take(sfd);
	// ANCHOR_END: use
	return 0;
}
