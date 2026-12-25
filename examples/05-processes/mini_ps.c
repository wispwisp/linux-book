// A tiny ps: read /proc/<pid>/stat of every process and print the
// process tree. Usage: mini_ps [root-pid]
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct proc {
	int pid, ppid, threads;
	char state;
	char comm[64];
	unsigned long minflt, utime, stime;
};

static struct proc procs[65536];
static int nprocs;

static int read_stat(int pid, struct proc *p)
{
	char path[64], buf[1024];
	snprintf(path, sizeof(path), "/proc/%d/stat", pid);
	FILE *f = fopen(path, "r");
	if (!f)
		return -1;	/* the process may have exited meanwhile */
	size_t n = fread(buf, 1, sizeof(buf) - 1, f);
	fclose(f);
	buf[n] = 0;

	/* field 2 is "(comm)" and comm may contain spaces and ')':
	 * the name ends at the LAST ')' */
	char *open = strchr(buf, '('), *close = strrchr(buf, ')');
	if (!open || !close)
		return -1;
	size_t len = close - open - 1;
	if (len >= sizeof(p->comm))
		len = sizeof(p->comm) - 1;
	memcpy(p->comm, open + 1, len);
	p->comm[len] = 0;
	p->pid = pid;

	/* fields 3.. : state ppid pgrp session tty_nr tpgid flags minflt
	 * cminflt majflt cmajflt utime stime cutime cstime priority nice
	 * num_threads ... */
	if (sscanf(close + 2, "%c %d %*d %*d %*d %*d %*u %lu %*u %*u %*u %lu %lu"
		   " %*d %*d %*d %*d %d", &p->state, &p->ppid, &p->minflt,
		   &p->utime, &p->stime, &p->threads) != 6)
		return -1;
	return 0;
}

static void print_tree(int pid, int depth)
{
	for (int i = 0; i < nprocs; i++) {
		struct proc *p = &procs[i];
		if (p->pid != pid)
			continue;
		printf("%7d %7d %c %3d %8lu %6lu  %*s%s\n", p->pid, p->ppid,
		       p->state, p->threads, p->minflt, p->utime + p->stime,
		       depth * 2, "", p->comm);
	}
	for (int i = 0; i < nprocs; i++)
		if (procs[i].ppid == pid && procs[i].pid != pid)
			print_tree(procs[i].pid, depth + 1);
}

int main(int argc, char **argv)
{
	int root = argc > 1 ? atoi(argv[1]) : 1;
	DIR *d = opendir("/proc");
	struct dirent *de;

	if (!d) {
		perror("/proc");
		return 1;
	}
	while ((de = readdir(d)) && nprocs < (int)(sizeof(procs) / sizeof(procs[0]))) {
		if (!isdigit((unsigned char)de->d_name[0]))
			continue;	/* not a process directory */
		if (read_stat(atoi(de->d_name), &procs[nprocs]) == 0)
			nprocs++;
	}
	closedir(d);

	printf("%7s %7s %c %3s %8s %6s  %s\n", "PID", "PPID", 'S', "THR",
	       "MINFLT", "TICKS", "COMMAND");
	print_tree(root, 0);
	return 0;
}
