// fdtable.c: what lives in the descriptor table and what lives in struct file.
// Lowest free number, shared offset after dup() and fork(), close-on-exec.
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static void die(const char *what)
{
	perror(what);
	exit(1);
}

// Print /proc/self/fdinfo/N on one line.
static void fdinfo(int fd)
{
	char path[64], line[128];
	FILE *f;

	snprintf(path, sizeof(path), "/proc/self/fdinfo/%d", fd);
	f = fopen(path, "r");
	if (!f)
		die(path);
	printf("  fdinfo %d:", fd);
	while (fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\n")] = '\0';
		for (char *p = line; *p; p++)
			if (*p == '\t')
				*p = ' ';
		printf("  %s", line);
	}
	printf("\n");
	fclose(f);
}

static off_t pos(int fd)
{
	return lseek(fd, 0, SEEK_CUR);
}

// ANCHOR: main
int main(void)
{
	const char *file = "/etc/passwd";
	int a, b, c, d, e;
	char buf[8];

	printf("1. the lowest free number is taken\n");
	a = open(file, O_RDONLY);
	b = open(file, O_RDONLY);
	c = open(file, O_RDONLY);
	printf("  open x3 -> %d %d %d\n", a, b, c);
	e = b;
	close(b);
	b = open(file, O_RDONLY);
	printf("  close(%d), open -> %d\n", e, b);

	printf("2. dup() shares struct file, a second open() does not\n");
	d = dup(a);
	if (read(a, buf, 5) != 5)
		die("read");
	printf("  read 5 bytes via fd %d: pos(%d)=%ld pos(dup %d)=%ld pos(other open %d)=%ld\n",
	       a, a, (long)pos(a), d, (long)pos(d), b, (long)pos(b));

	printf("3. fork() copies the table, the files are shared\n");
	if (fork() == 0) {
		if (read(a, buf, 5) != 5)
			die("child read");
		_exit(0);
	}
	wait(NULL);
	printf("  child read 5 bytes via fd %d: parent sees pos=%ld\n", a, (long)pos(a));

	printf("4. flags: O_CLOEXEC is a table bit, O_APPEND is in struct file\n");
	e = open("/dev/null", O_WRONLY | O_APPEND | O_CLOEXEC);
	fdinfo(e);
	d = dup(e);
	fdinfo(d);
	return 0;
}
// ANCHOR_END: main
