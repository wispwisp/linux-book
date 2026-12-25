/* pipeatomic: several writers share one pipe; does each write() stay whole?
 * Usage: pipeatomic RECORD_SIZE [WRITERS] [RECORDS_PER_WRITER]
 * Every writer fills its records with its own letter, so the stream is a
 * sequence of runs of equal letters. If every write() is atomic, each run
 * consists of whole records and its length is a multiple of RECORD_SIZE.
 * A run of any other length means that a write() was split by another writer.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

int main(int argc, char **argv)
{
	size_t rec = argc > 1 ? strtoul(argv[1], NULL, 0) : 4096;
	int writers = argc > 2 ? atoi(argv[2]) : 4;
	int records = argc > 3 ? atoi(argv[3]) : 2000;
	char *buf = malloc(rec);
	static char rbuf[65536];
	int fd[2];

	if (!buf || pipe(fd) < 0) {
		perror("setup");
		return 1;
	}
	for (int w = 0; w < writers; w++) {
		if (fork() == 0) {
			close(fd[0]);
			memset(buf, 'A' + w, rec);
			for (int i = 0; i < records; i++)
				if (write(fd[1], buf, rec) != (ssize_t)rec) {
					perror("write");
					_exit(1);
				}
			_exit(0);
		}
	}
	close(fd[1]);	/* the reader must not keep a write end, or EOF never comes */

	// ANCHOR: reader
	long bytes = 0, runs = 0, torn = 0;
	size_t runlen = 0;
	char cur = 0;
	ssize_t n;
	while ((n = read(fd[0], rbuf, sizeof(rbuf))) > 0) {
		for (ssize_t i = 0; i < n; i++) {
			if (rbuf[i] != cur) {
				if (runlen % rec)
					torn++;
				if (runlen)
					runs++;
				cur = rbuf[i];
				runlen = 0;
			}
			runlen++;
		}
		bytes += n;
	}
	if (runlen % rec)
		torn++;
	runs++;
	// ANCHOR_END: reader
	while (wait(NULL) > 0)
		;
	printf("record=%-6zu writers=%d bytes=%-9ld runs=%-6ld torn_runs=%ld\n",
	       rec, writers, bytes, runs, torn);
	return 0;
}
