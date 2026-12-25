/*
 * kver.c - compare two kernel versions that a user-space program can see:
 * the one baked into the uapi headers at compile time (linux-libc-dev)
 * and the one of the kernel that actually runs the program (uname(2)).
 */
#include <stdio.h>
#include <stdlib.h>
#include <sys/utsname.h>
#include <linux/version.h>

int main(void)
{
	// ANCHOR: body
	struct utsname u;

	if (uname(&u) != 0) {
		perror("uname");
		return EXIT_FAILURE;
	}

	/* Compile time: macros from /usr/include/linux/version.h */
	printf("headers: LINUX_VERSION_CODE = %d = %d.%d.%d\n",
	       LINUX_VERSION_CODE,
	       LINUX_VERSION_CODE >> 16,
	       (LINUX_VERSION_CODE >> 8) & 0xff,
	       LINUX_VERSION_CODE & 0xff);

	/* Run time: fields of struct new_utsname filled in by the kernel */
	printf("kernel:  sysname = %s\n", u.sysname);
	printf("kernel:  release = %s\n", u.release);
	printf("kernel:  version = %s\n", u.version);
	printf("kernel:  machine = %s\n", u.machine);
	// ANCHOR_END: body
	return EXIT_SUCCESS;
}
