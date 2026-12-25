/*
 * LD_PRELOAD library: log every open()/openat() that goes through the
 * dynamic symbol lookup, then call the real function found with RTLD_NEXT.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <unistd.h>

// ANCHOR: wrapper
typedef int (*openat_fn)(int, const char *, int, ...);

int openat(int dirfd, const char *path, int flags, ...)
{
	static openat_fn real_openat;
	mode_t mode = 0;

	if (!real_openat)       /* the next definition after ours: libc's */
		real_openat = (openat_fn)dlsym(RTLD_NEXT, "openat");
	if (flags & (O_CREAT | O_TMPFILE)) {
		va_list ap;
		va_start(ap, flags);
		mode = va_arg(ap, mode_t);
		va_end(ap);
	}
	int fd = real_openat(dirfd, path, flags, mode);
	dprintf(STDERR_FILENO, "[preload] openat(\"%s\") = %d\n", path, fd);
	return fd;
}
// ANCHOR_END: wrapper

/* open() is openat(AT_FDCWD, ...); the *64 names are aliases on x86-64. */
int open(const char *path, int flags, ...)
{
	mode_t mode = 0;
	if (flags & (O_CREAT | O_TMPFILE)) {
		va_list ap;
		va_start(ap, flags);
		mode = va_arg(ap, mode_t);
		va_end(ap);
	}
	return openat(AT_FDCWD, path, flags, mode);
}

int open64(const char *path, int flags, ...) __attribute__((alias("open")));
int openat64(int dirfd, const char *path, int flags, ...) __attribute__((alias("openat")));

__attribute__((constructor)) static void hello(void)
{
	dprintf(STDERR_FILENO, "[preload] loaded into pid %d\n", getpid());
}
