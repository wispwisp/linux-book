// List an initramfs image: one or more "newc" cpio archives, concatenated.
// Stops at the first compressed member and tells which compressor it is.
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

// ANCHOR: field
// Every header field is 8 ASCII hex digits.
static unsigned long field(const char *hdr, int i)
{
	char buf[9];

	memcpy(buf, hdr + 6 + 8 * i, 8);
	buf[8] = 0;
	return strtoul(buf, NULL, 16);
}
// ANCHOR_END: field

static const char *compressor(const unsigned char *p)
{
	if (p[0] == 0x1f && p[1] == 0x8b)
		return "gzip";
	if (!memcmp(p, "\x28\xb5\x2f\xfd", 4))
		return "zstd";
	if (!memcmp(p, "\xfd" "7zXZ", 5))
		return "xz";
	if (!memcmp(p, "\x02\x21\x4c\x18", 4))
		return "lz4";
	return NULL;
}

int main(int argc, char *argv[])
{
	if (argc != 2) {
		fprintf(stderr, "usage: %s initramfs.img\n", argv[0]);
		return 2;
	}
	int fd = open(argv[1], O_RDONLY);
	struct stat st;
	if (fd < 0 || fstat(fd, &st) < 0) {
		perror(argv[1]);
		return 1;
	}
	const char *img = mmap(NULL, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
	if (img == MAP_FAILED) {
		perror("mmap");
		return 1;
	}

	size_t off = 0, size = st.st_size;
	int archive = 0, files = 0;
	// ANCHOR: loop
	while (off + 110 <= size) {
		const char *h = img + off;
		if (h[0] == 0) {		// zero padding between archives
			off += 4;
			continue;
		}
		const char *c = compressor((const unsigned char *)h);
		if (c) {
			printf("@%zu: %s-compressed data, %zu bytes to the end\n",
			       off, c, size - off);
			break;
		}
		if (memcmp(h, "07070", 5)) {
			fprintf(stderr, "@%zu: no cpio magic\n", off);
			return 1;
		}
		if (files == 0)
			printf("archive %d at offset %zu\n", ++archive, off);
		unsigned long mode = field(h, 1), uid = field(h, 2), gid = field(h, 3);
		unsigned long fsize = field(h, 6), namesize = field(h, 11);
		const char *name = h + 110;
		// The name follows the header, then data; each is padded to 4 bytes.
		size_t data = (off + 110 + namesize + 3) & ~3UL;
		off = (data + fsize + 3) & ~3UL;
		if (!strcmp(name, "TRAILER!!!")) {
			printf("  (%d entries)\n", files);
			files = 0;
			continue;
		}
		files++;
		printf("  %06lo %4lu %4lu %9lu %s\n", mode, uid, gid, fsize, name);
	}
	// ANCHOR_END: loop
	return 0;
}
