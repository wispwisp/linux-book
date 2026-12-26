/* cpiols: list a "newc" cpio archive read from stdin, the format of
 * RPM payloads and of the initramfs that the kernel unpacks at boot.
 * Usage: rpm2cpio FILE.rpm | cpiols */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ANCHOR: header
/* A 110-byte header: the magic "070701" and 13 fields of 8 hex digits:
 *   ino mode uid gid nlink mtime filesize devmajor devminor
 *   rdevmajor rdevminor namesize check
 * then the file name (namesize bytes with '\0'), padding to 4 bytes,
 * the file data (filesize bytes), padding to 4 bytes. */
// ANCHOR_END: header

static unsigned long hex8(const char *p)
{
	char s[9];

	memcpy(s, p, 8);
	s[8] = '\0';
	return strtoul(s, NULL, 16);
}

/* Skip n bytes of stdin (it may be a pipe, so no fseek). */
static void skip(unsigned long n)
{
	while (n--)
		if (getchar() == EOF)
			exit(1);
}

int main(void)
{
	char h[110], name[4096];
	unsigned long v[13], pad, pos = 0;

	printf("%-10s %6s %8s  %s\n", "MODE", "UID", "SIZE", "NAME");
	// ANCHOR: loop
	while (fread(h, 1, 110, stdin) == 110) {
		if (memcmp(h, "070701", 6) && memcmp(h, "070702", 6)) {
			fprintf(stderr, "bad magic at %lu\n", pos);
			return 1;
		}
		for (int i = 0; i < 13; i++)
			v[i] = hex8(h + 6 + 8 * i);
		if (v[11] == 0 || v[11] > sizeof(name) ||
		    fread(name, 1, v[11], stdin) != v[11])
			return 1;
		name[v[11] - 1] = '\0';	/* namesize counts the trailing NUL */
		/* header + name are padded to a multiple of 4 bytes */
		pad = (4 - (110 + v[11]) % 4) % 4;
		skip(pad);
		pos += 110 + v[11] + pad;
		if (strcmp(name, "TRAILER!!!") == 0)	/* end of archive */
			break;
		printf("%-10lo %6lu %8lu  %s\n", v[1], v[2], v[6], name);
		/* file data, padded to a multiple of 4 bytes as well */
		pad = (4 - v[6] % 4) % 4;
		skip(v[6] + pad);
		pos += v[6] + pad;
	}
	// ANCHOR_END: loop
	return 0;
}
