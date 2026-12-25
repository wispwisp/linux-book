/*
 * uring_cat: read a whole file with liburing, keeping up to QD reads
 * in flight; compare the checksum with plain read().
 * Usage: uring_cat FILE
 * Exit code 77 means io_uring is not available (seccomp, sysctl).
 */
#include <fcntl.h>
#include <liburing.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

#define QD	4
#define BS	(16 * 1024)

static unsigned long sum(const unsigned char *p, size_t n, unsigned long s)
{
	while (n--)
		s = s * 31 + *p++;
	return s;
}

int main(int argc, char **argv)
{
	static unsigned char bufs[QD][BS];
	struct io_uring ring;
	struct stat st;
	off_t next = 0;
	unsigned long s_uring = 0, s_plain = 0;
	unsigned char *all;
	int free_slot[QD], nfree = QD;
	int fd, ret, inflight = 0, sqes = 0, cqes = 0, i;

	if (argc != 2)
		return 2;
	fd = open(argv[1], O_RDONLY);
	if (fd < 0 || fstat(fd, &st) < 0) {
		perror(argv[1]);
		return 1;
	}
	all = malloc(st.st_size + 1);
	for (i = 0; i < QD; i++)
		free_slot[i] = i;

	// ANCHOR: init
	ret = io_uring_queue_init(QD, &ring, 0);
	if (ret < 0) {
		printf("io_uring_queue_init: %s\n", strerror(-ret));
		return 77;
	}
	// ANCHOR_END: init

	// ANCHOR: loop
	while (next < st.st_size || inflight) {
		struct io_uring_cqe *cqe;

		/* fill free slots with reads at increasing offsets */
		while (next < st.st_size && nfree > 0) {
			struct io_uring_sqe *sqe = io_uring_get_sqe(&ring);
			int slot = free_slot[--nfree];

			io_uring_prep_read(sqe, fd, bufs[slot], BS, next);
			/* user_data carries the offset and the buffer slot */
			io_uring_sqe_set_data64(sqe, (__u64)next << 8 | slot);
			next += BS;
			inflight++;
			sqes++;
		}
		io_uring_submit_and_wait(&ring, 1);	/* one io_uring_enter() */

		while (io_uring_peek_cqe(&ring, &cqe) == 0) {
			__u64 data = io_uring_cqe_get_data64(cqe);
			off_t off = data >> 8;
			int slot = data & 0xff;

			if (cqe->res < 0) {
				fprintf(stderr, "read at %lld: %s\n", (long long)off,
					strerror(-cqe->res));
				return 1;
			}
			memcpy(all + off, bufs[slot], cqe->res);
			free_slot[nfree++] = slot;
			io_uring_cqe_seen(&ring, cqe);	/* advance the CQ head */
			inflight--;
			cqes++;
		}
	}
	// ANCHOR_END: loop
	io_uring_queue_exit(&ring);

	s_uring = sum(all, st.st_size, 0);
	if (pread(fd, all, st.st_size, 0) != st.st_size)
		return 1;
	s_plain = sum(all, st.st_size, 0);
	printf("%lld bytes, %d SQEs, %d CQEs, checksum %s\n", (long long)st.st_size,
	       sqes, cqes, s_uring == s_plain ? "matches read()" : "DIFFERS");
	return s_uring == s_plain ? 0 : 1;
}
