/* arls: list (and optionally extract) members of a Unix "ar" archive.
 * A .deb file is such an archive. Usage:
 *   arls FILE            list members with offsets and payload type
 *   arls FILE MEMBER     copy MEMBER's contents to stdout */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ANCHOR: header
#define AR_MAGIC "!<arch>\n"	/* 8 bytes at the start of every archive */

struct ar_hdr {			/* 60 bytes, all fields are ASCII text */
	char name[16];		/* "debian-binary   ", GNU ar adds '/' */
	char date[12];		/* mtime, decimal seconds since the epoch */
	char uid[6], gid[6];	/* decimal */
	char mode[8];		/* octal */
	char size[10];		/* decimal size of the member data */
	char fmag[2];		/* "`\n" terminates the header */
};
// ANCHOR_END: header

/* Guess the format of member data by its first bytes ("magic numbers"). */
static const char *kind(const unsigned char *p, size_t n)
{
	if (n >= 2 && p[0] == 0x1f && p[1] == 0x8b)
		return "gzip";
	if (n >= 4 && !memcmp(p, "\x28\xb5\x2f\xfd", 4))
		return "zstd";
	if (n >= 6 && !memcmp(p, "\xfd" "7zXZ\0", 6))
		return "xz";
	if (n >= 262 && !memcmp(p + 257, "ustar", 5))
		return "tar";
	return "data";
}

/* Copy a fixed-width text field and strip trailing spaces (and '/'). */
static void field(char *dst, const char *src, size_t len)
{
	memcpy(dst, src, len);
	dst[len] = '\0';
	for (size_t i = len; i > 0 && (dst[i - 1] == ' ' || dst[i - 1] == '/'); i--)
		dst[i - 1] = '\0';
}

int main(int argc, char **argv)
{
	char magic[8], name[17], size_s[11];
	struct ar_hdr h;
	FILE *f;

	if (argc < 2 || !(f = fopen(argv[1], "rb"))) {
		fprintf(stderr, "usage: arls FILE [MEMBER]\n");
		return 2;
	}
	if (fread(magic, 1, 8, f) != 8 || memcmp(magic, AR_MAGIC, 8)) {
		fprintf(stderr, "%s: not an ar archive\n", argv[1]);
		return 1;
	}
	if (argc == 2)
		printf("%-8s %-16s %8s  %s\n", "OFFSET", "NAME", "SIZE", "CONTENT");
	// ANCHOR: loop
	while (fread(&h, sizeof(h), 1, f) == 1) {
		long off = ftell(f);	/* data starts right after the header */
		unsigned char head[512];
		size_t n, size;

		if (memcmp(h.fmag, "`\n", 2)) {
			fprintf(stderr, "bad header at %ld\n", off - 60);
			return 1;
		}
		field(name, h.name, 16);
		field(size_s, h.size, 10);
		size = strtoul(size_s, NULL, 10);
		if (argc == 3 && strcmp(name, argv[2]) == 0) {
			for (size_t left = size; left > 0; left -= n) {
				n = fread(head, 1, left < sizeof(head) ? left : sizeof(head), f);
				if (n == 0)
					return 1;
				fwrite(head, 1, n, stdout);
			}
			return 0;
		}
		n = fread(head, 1, size < sizeof(head) ? size : sizeof(head), f);
		if (argc == 2)
			printf("%-8ld %-16s %8zu  %s\n", off, name, size, kind(head, n));
		/* members are aligned to an even offset: skip a padding byte */
		fseek(f, off + (long)size + (long)(size & 1), SEEK_SET);
	}
	// ANCHOR_END: loop
	return argc == 3;	/* member not found */
}
