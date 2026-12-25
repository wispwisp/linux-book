/*
 * rawfuse: a FUSE file system without libfuse, speaking the /dev/fuse
 * protocol directly.  Needs root (it calls mount(2) itself).
 *
 *   rawfuse MOUNTPOINT
 *
 * The root directory has two files:
 *   hello   - fixed text, read through the page cache
 *   whoami  - generated for every read() from the request header
 * Every request from the kernel is logged to stderr.  Stop it with
 * "umount MOUNTPOINT".
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/fuse.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <unistd.h>

#define ROOT_ID   FUSE_ROOT_ID          /* 1: the root directory */
#define HELLO_ID  2
#define WHOAMI_ID 3

static const char hello[] = "hello from user space\n";
static int fd;

// ANCHOR: reply
/* A reply is fuse_out_header + payload, written with one write() */
static void reply(uint64_t unique, int error, const void *data, size_t len)
{
	struct fuse_out_header oh = {
		.len = sizeof(oh) + (error ? 0 : len),
		.error = error,                 /* 0 or a negative errno */
		.unique = unique,               /* matches the request */
	};
	struct iovec iov[2] = { { &oh, sizeof(oh) }, { (void *)data, len } };

	if (writev(fd, iov, error || !len ? 1 : 2) < 0)
		perror("writev /dev/fuse");
}
// ANCHOR_END: reply

static void fill_attr(uint64_t id, struct fuse_attr *a)
{
	memset(a, 0, sizeof(*a));
	a->ino = id;
	a->nlink = 1;
	a->blksize = 4096;
	if (id == ROOT_ID) {
		a->mode = S_IFDIR | 0755;
		a->nlink = 2;
	} else if (id == HELLO_ID) {
		a->mode = S_IFREG | 0444;
		a->size = sizeof(hello) - 1;
	} else {
		a->mode = S_IFREG | 0444;
		a->size = 4096;                 /* upper bound, real length varies */
	}
}

static uint64_t name_to_id(const char *name)
{
	if (!strcmp(name, "hello"))
		return HELLO_ID;
	if (!strcmp(name, "whoami"))
		return WHOAMI_ID;
	return 0;
}

/* Append one struct fuse_dirent; returns the new length */
static size_t add_dirent(char *buf, size_t len, uint64_t ino, uint64_t off,
			 uint32_t type, const char *name)
{
	struct fuse_dirent *d = (struct fuse_dirent *)(buf + len);

	d->ino = ino;
	d->off = off;                           /* cookie of the next entry */
	d->namelen = strlen(name);
	d->type = type;
	memcpy(d->name, name, d->namelen);
	return len + FUSE_DIRENT_SIZE(d);
}

// ANCHOR: loop
static void serve(void)
{
	static char buf[FUSE_MIN_READ_BUFFER + (1 << 20)];

	for (;;) {
		ssize_t n = read(fd, buf, sizeof(buf));   /* one request per read */
		if (n < 0) {
			if (errno == EINTR || errno == ENOENT)
				continue;
			if (errno == ENODEV)                  /* unmounted */
				return;
			perror("read /dev/fuse");
			return;
		}
		struct fuse_in_header *ih = (struct fuse_in_header *)buf;
		void *arg = buf + sizeof(*ih);

		fprintf(stderr, "op %2u unique %-4llu node %llu pid %u",
			ih->opcode, (unsigned long long)ih->unique,
			(unsigned long long)ih->nodeid, ih->pid);

		switch (ih->opcode) {
		case FUSE_INIT: {
			struct fuse_init_in *in = arg;
			struct fuse_init_out out = {
				.major = FUSE_KERNEL_VERSION,
				.minor = FUSE_KERNEL_MINOR_VERSION,
				.max_readahead = in->max_readahead,
				.max_write = 1 << 20,
			};
			fprintf(stderr, " INIT kernel %u.%u\n", in->major, in->minor);
			reply(ih->unique, 0, &out, sizeof(out));
			break;
		}
		case FUSE_LOOKUP: {
			const char *name = arg;            /* NUL-terminated */
			struct fuse_entry_out out = { 0 };
			uint64_t id = ih->nodeid == ROOT_ID ? name_to_id(name) : 0;

			fprintf(stderr, " LOOKUP \"%s\"\n", name);
			if (!id) {
				reply(ih->unique, -ENOENT, NULL, 0);
				break;
			}
			out.nodeid = id;
			out.entry_valid = 1;               /* seconds the kernel may cache */
			out.attr_valid = 1;
			fill_attr(id, &out.attr);
			reply(ih->unique, 0, &out, sizeof(out));
			break;
		}
		case FUSE_GETATTR: {
			struct fuse_attr_out out = { .attr_valid = 1 };

			fprintf(stderr, " GETATTR\n");
			fill_attr(ih->nodeid, &out.attr);
			reply(ih->unique, 0, &out, sizeof(out));
			break;
		}
		case FUSE_OPEN:
		case FUSE_OPENDIR: {
			struct fuse_open_out out = { 0 };

			fprintf(stderr, " %s\n", ih->opcode == FUSE_OPEN ? "OPEN" : "OPENDIR");
			if (ih->nodeid == WHOAMI_ID)
				out.open_flags = FOPEN_DIRECT_IO;   /* no page cache */
			reply(ih->unique, 0, &out, sizeof(out));
			break;
		}
		case FUSE_READ: {
			struct fuse_read_in *in = arg;
			char text[128];
			const char *src = hello;
			size_t len = sizeof(hello) - 1;

			fprintf(stderr, " READ offset %llu size %u\n",
				(unsigned long long)in->offset, in->size);
			if (ih->nodeid == WHOAMI_ID) {
				len = snprintf(text, sizeof(text), "uid %u gid %u pid %u\n",
					       ih->uid, ih->gid, ih->pid);
				src = text;
			}
			if (in->offset >= len)
				len = 0;
			else
				len -= in->offset;
			if (len > in->size)
				len = in->size;
			reply(ih->unique, 0, src + in->offset, len);
			break;
		}
		case FUSE_READDIR: {
			struct fuse_read_in *in = arg;
			char out[512];
			size_t len = 0;

			fprintf(stderr, " READDIR offset %llu\n", (unsigned long long)in->offset);
			/* offset is the cookie of the next entry to return */
			if (in->offset < 1)
				len = add_dirent(out, len, ROOT_ID, 1, S_IFDIR >> 12, ".");
			if (in->offset < 2)
				len = add_dirent(out, len, ROOT_ID, 2, S_IFDIR >> 12, "..");
			if (in->offset < 3)
				len = add_dirent(out, len, HELLO_ID, 3, S_IFREG >> 12, "hello");
			if (in->offset < 4)
				len = add_dirent(out, len, WHOAMI_ID, 4, S_IFREG >> 12, "whoami");
			reply(ih->unique, 0, out, len);
			break;
		}
		case FUSE_STATFS: {
			struct fuse_statfs_out out = { .st = { .bsize = 4096, .namelen = 255 } };

			fprintf(stderr, " STATFS\n");
			reply(ih->unique, 0, &out, sizeof(out));
			break;
		}
		case FUSE_FORGET:
		case FUSE_BATCH_FORGET:
			fprintf(stderr, " FORGET (no reply)\n");
			break;                             /* the kernel expects no reply */
		case FUSE_RELEASE:
		case FUSE_RELEASEDIR:
		case FUSE_FLUSH:
			fprintf(stderr, " %s\n", ih->opcode == FUSE_FLUSH ? "FLUSH" :
				ih->opcode == FUSE_RELEASE ? "RELEASE" : "RELEASEDIR");
			reply(ih->unique, 0, NULL, 0);
			break;
		case FUSE_DESTROY:
			fprintf(stderr, " DESTROY\n");
			reply(ih->unique, 0, NULL, 0);
			return;
		default:
			fprintf(stderr, " -> ENOSYS\n");
			reply(ih->unique, -ENOSYS, NULL, 0);
		}
	}
}
// ANCHOR_END: loop

// ANCHOR: mount
int main(int argc, char **argv)
{
	char opts[128];

	if (argc != 2) {
		fprintf(stderr, "usage: %s MOUNTPOINT\n", argv[0]);
		return 2;
	}
	fd = open("/dev/fuse", O_RDWR | O_CLOEXEC);
	if (fd < 0) {
		perror("/dev/fuse");
		return 1;
	}
	/* The kernel learns which /dev/fuse connection serves this mount from fd= */
	snprintf(opts, sizeof(opts), "fd=%d,rootmode=40000,user_id=%u,group_id=%u",
		 fd, getuid(), getgid());
	if (mount("rawfuse", argv[1], "fuse.rawfuse", MS_NOSUID | MS_NODEV, opts) < 0) {
		perror("mount");
		return 1;
	}
	serve();
	return 0;
}
// ANCHOR_END: mount
