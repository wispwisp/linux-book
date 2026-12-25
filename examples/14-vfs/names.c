// names.c: an inode lives as long as it has names or open files.
// Shows hard links, unlink of an open file, O_TMPFILE and rename.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void die(const char *what)
{
	perror(what);
	exit(1);
}

// Print inode number and link count for a name.
static void show_name(const char *name)
{
	struct stat st;

	if (stat(name, &st) < 0)
		die(name);
	printf("  stat(%s): ino=%lu nlink=%lu size=%ld\n", name,
	       (unsigned long)st.st_ino, (unsigned long)st.st_nlink,
	       (long)st.st_size);
}

// Print what /proc/self/fd/N says: the dentry name the file was opened by.
static void show_fd(int fd)
{
	char link[64], target[4096];
	struct stat st;
	ssize_t n;
	char *base;

	snprintf(link, sizeof(link), "/proc/self/fd/%d", fd);
	n = readlink(link, target, sizeof(target) - 1);
	if (n < 0)
		die("readlink");
	target[n] = '\0';
	base = strrchr(target, '/');
	if (fstat(fd, &st) < 0)
		die("fstat");
	printf("  fd %d -> \"%s\" ino=%lu nlink=%lu\n", fd, base ? base + 1 : target,
	       (unsigned long)st.st_ino, (unsigned long)st.st_nlink);
}

// ANCHOR: main
int main(int argc, char **argv)
{
	const char *dir = argc > 1 ? argv[1] : "build/names.d";
	char buf[64], fdpath[64];
	int fd, tfd;
	ssize_t n;

	mkdir(dir, 0755);
	if (chdir(dir) < 0)
		die(dir);
	unlink("a"); unlink("b"); unlink("c"); unlink("d"); unlink("e");

	printf("1. two names, one inode\n");
	fd = open("a", O_CREAT | O_WRONLY | O_TRUNC, 0644);
	if (fd < 0 || write(fd, "hello\n", 6) != 6)
		die("create a");
	close(fd);
	if (link("a", "b") < 0)
		die("link");
	show_name("a");
	show_name("b");

	printf("2. remove both names while the file is open\n");
	fd = open("a", O_RDONLY);
	if (fd < 0)
		die("open a");
	unlink("a");
	unlink("b");
	show_fd(fd);
	n = read(fd, buf, sizeof(buf) - 1);
	buf[n > 0 ? n : 0] = '\0';
	printf("  read() still works: %zd bytes \"%.*s\"\n", n, (int)(n > 0 ? n - 1 : 0), buf);
	snprintf(fdpath, sizeof(fdpath), "/proc/self/fd/%d", fd);
	if (linkat(AT_FDCWD, fdpath, AT_FDCWD, "c", AT_SYMLINK_FOLLOW) < 0)
		printf("  linkat() to bring it back: %s\n", strerror(errno));
	close(fd);

	printf("3. O_TMPFILE: an inode that never had a name\n");
	tfd = open(".", O_TMPFILE | O_RDWR, 0644);
	if (tfd < 0)
		die("O_TMPFILE");
	if (write(tfd, "tmp\n", 4) != 4)
		die("write tmp");
	show_fd(tfd);
	snprintf(fdpath, sizeof(fdpath), "/proc/self/fd/%d", tfd);
	if (linkat(AT_FDCWD, fdpath, AT_FDCWD, "d", AT_SYMLINK_FOLLOW) < 0)
		die("linkat tmpfile");
	printf("  linkat() gave it a name:\n");
	show_name("d");
	show_fd(tfd);
	close(tfd);

	printf("4. rename keeps the open file, the fd follows the new name\n");
	fd = open("d", O_RDONLY);
	if (fd < 0)
		die("open d");
	if (rename("d", "e") < 0)
		die("rename");
	show_fd(fd);
	close(fd);
	unlink("e");
	return 0;
}
// ANCHOR_END: main
