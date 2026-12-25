/*
 * uring_raw: io_uring without liburing. Set up a ring with the raw
 * system calls, map the SQ ring, the CQ ring and the SQE array, submit
 * a NOP and a READ of a file, and reap both completions.
 * Usage: uring_raw FILE
 * Exit code 77 means io_uring is not available (seccomp, sysctl).
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <linux/io_uring.h>
#include <sys/mman.h>
#include <sys/syscall.h>

// ANCHOR: ring
struct ring {
	int fd;
	unsigned *sq_head, *sq_tail, *sq_mask, *sq_array;
	unsigned *cq_head, *cq_tail, *cq_mask;
	struct io_uring_sqe *sqes;
	struct io_uring_cqe *cqes;
};
// ANCHOR_END: ring

static int ring_init(struct ring *r, unsigned entries)
{
	struct io_uring_params p;
	void *sq, *cq;
	size_t sq_len, cq_len;

	// ANCHOR: setup
	memset(&p, 0, sizeof(p));
	r->fd = syscall(SYS_io_uring_setup, entries, &p);
	if (r->fd < 0)
		return -errno;
	printf("io_uring_setup: fd %d, sq_entries %u, cq_entries %u, features 0x%x\n",
	       r->fd, p.sq_entries, p.cq_entries, p.features);

	sq_len = p.sq_off.array + p.sq_entries * sizeof(unsigned);
	cq_len = p.cq_off.cqes + p.cq_entries * sizeof(struct io_uring_cqe);
	sq = mmap(NULL, sq_len, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_POPULATE,
		  r->fd, IORING_OFF_SQ_RING);
	cq = mmap(NULL, cq_len, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_POPULATE,
		  r->fd, IORING_OFF_CQ_RING);
	r->sqes = mmap(NULL, p.sq_entries * sizeof(struct io_uring_sqe),
		       PROT_READ | PROT_WRITE, MAP_SHARED | MAP_POPULATE,
		       r->fd, IORING_OFF_SQES);
	if (sq == MAP_FAILED || cq == MAP_FAILED || r->sqes == MAP_FAILED)
		return -errno;
	// ANCHOR_END: setup

	r->sq_head = sq + p.sq_off.head;
	r->sq_tail = sq + p.sq_off.tail;
	r->sq_mask = sq + p.sq_off.ring_mask;
	r->sq_array = sq + p.sq_off.array;
	r->cq_head = cq + p.cq_off.head;
	r->cq_tail = cq + p.cq_off.tail;
	r->cq_mask = cq + p.cq_off.ring_mask;
	r->cqes = cq + p.cq_off.cqes;
	return 0;
}

// ANCHOR: submit
/* Producer side of the SQ: fill the slot at tail, then publish the tail. */
static struct io_uring_sqe *get_sqe(struct ring *r)
{
	unsigned tail = *r->sq_tail;	/* only we write the SQ tail */
	unsigned head = __atomic_load_n(r->sq_head, __ATOMIC_ACQUIRE);
	unsigned idx = tail & *r->sq_mask;

	if (tail - head > *r->sq_mask)	/* all sq_mask + 1 slots are in use */
		return NULL;
	r->sq_array[idx] = idx;
	memset(&r->sqes[idx], 0, sizeof(struct io_uring_sqe));
	return &r->sqes[idx];
}

static void publish_sqe(struct ring *r)
{
	/* the SQE contents must be visible before the new tail */
	__atomic_store_n(r->sq_tail, *r->sq_tail + 1, __ATOMIC_RELEASE);
}
// ANCHOR_END: submit

int main(int argc, char **argv)
{
	static char buf[64];
	struct ring r;
	struct io_uring_sqe *sqe;
	int fd, ret, i;
	unsigned head;

	if (argc != 2)
		return 2;
	fd = open(argv[1], O_RDONLY);
	if (fd < 0) {
		perror(argv[1]);
		return 1;
	}
	ret = ring_init(&r, 8);
	if (ret < 0) {
		printf("io_uring_setup: %s (%s)\n", strerror(-ret), strerrorname_np(-ret));
		return 77;
	}

	// ANCHOR: use
	sqe = get_sqe(&r);
	sqe->opcode = IORING_OP_NOP;
	sqe->user_data = 1;
	publish_sqe(&r);

	sqe = get_sqe(&r);
	sqe->opcode = IORING_OP_READ;
	sqe->fd = fd;
	sqe->addr = (unsigned long)buf;
	sqe->len = sizeof(buf) - 1;
	sqe->off = 0;
	sqe->user_data = 2;
	publish_sqe(&r);

	/* submit 2 SQEs and wait until at least 2 CQEs are posted */
	ret = syscall(SYS_io_uring_enter, r.fd, 2, 2, IORING_ENTER_GETEVENTS, NULL, 0);
	printf("io_uring_enter: submitted %d\n", ret);

	/* consumer side of the CQ: read entries between head and tail */
	head = *r.cq_head;
	for (i = 0; head != __atomic_load_n(r.cq_tail, __ATOMIC_ACQUIRE); head++, i++) {
		struct io_uring_cqe *cqe = &r.cqes[head & *r.cq_mask];

		printf("cqe: user_data %llu, res %d, flags 0x%x\n",
		       (unsigned long long)cqe->user_data, cqe->res, cqe->flags);
	}
	__atomic_store_n(r.cq_head, head, __ATOMIC_RELEASE);	/* free the slots */
	// ANCHOR_END: use
	printf("data: %.20s...\n", buf);
	return 0;
}
