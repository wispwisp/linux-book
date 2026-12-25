/* sysvshm: a System V shared memory segment from creation to removal.
 * Shows the id layout, the backing shmem file in /proc/self/maps and
 * what IPC_RMID does to a segment that is still attached.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ipc.h>
#include <sys/shm.h>
#include <unistd.h>

static void show_mapping(const void *addr)
{
	char line[512], want[32];
	FILE *f = fopen("/proc/self/maps", "r");

	snprintf(want, sizeof(want), "%lx-", (unsigned long)addr);
	while (f && fgets(line, sizeof(line), f))
		if (strncmp(line, want, strlen(want)) == 0) {
			char out[512], *o = out;	/* squeeze the padding */
			for (char *c = line; *c; c++)
				if (!(*c == ' ' && c[1] == ' '))
					*o++ = *c;
			*o = '\0';
			printf("maps: %s", out);
		}
	if (f)
		fclose(f);
}

static void ipcs(int id)
{
	char cmd[128];
	fflush(stdout);
	/* print the ipcs header and our segment only */
	snprintf(cmd, sizeof(cmd), "ipcs -m | awk 'NR==3 || $2==%d'", id);
	if (system(cmd) != 0)
		fprintf(stderr, "ipcs failed\n");
}

/* Create and immediately remove N private segments, printing their ids. */
static void ids(int n)
{
	for (int i = 0; i < n; i++) {
		int id = shmget(IPC_PRIVATE, 4096, 0600);
		if (id < 0) {
			perror("shmget");
			return;
		}
		shmctl(id, IPC_RMID, NULL);
		if (i < 3 || i >= n - 3)
			printf("segment %2d: id=%-6d seq=%d index=%d\n", i, id, id >> 15,
			       id & 0x7fff);
		else if (i == 3)
			printf("...\n");
	}
}

int main(int argc, char **argv)
{
	if (argc == 3 && strcmp(argv[1], "ids") == 0) {
		ids(atoi(argv[2]));
		return 0;
	}
	key_t key = 0x13000000 | (getpid() & 0xffff);
	// ANCHOR: create
	int id = shmget(key, 8192, IPC_CREAT | IPC_EXCL | 0600);
	if (id < 0) {
		perror("shmget");
		return 1;
	}
	char *p = shmat(id, NULL, 0);
	if (p == (void *)-1) {
		perror("shmat");
		return 1;
	}
	// ANCHOR_END: create
	printf("key=%#x id=%d (seq=%d, index=%d)\n", key, id, id >> 15, id & 0x7fff);
	strcpy(p, "hello");
	show_mapping(p);
	ipcs(id);

	shmctl(id, IPC_RMID, NULL);	/* still attached: only marked for destruction */
	printf("after IPC_RMID:\n");
	ipcs(id);
	printf("shmget(key) now: %d\n", shmget(key, 0, 0));
	printf("p still reads \"%s\"\n", p);
	shmdt(p);			/* last detach destroys the segment */
	printf("after shmdt: shmctl(IPC_STAT) = %d\n", shmctl(id, IPC_STAT, &(struct shmid_ds){0}));
	return 0;
}
