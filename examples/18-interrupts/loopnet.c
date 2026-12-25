// loopnet: send UDP datagrams over loopback from a task pinned to one CPU
// and show which CPU ran the NET_RX softirq for them.
//
//   loopnet CPU COUNT
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <unistd.h>

#define MAX_CPU 256

// NET_RX (or NET_TX) counters for every CPU from /proc/softirqs.
static int net_counts(const char *vec, unsigned long *v)
{
	FILE *f = fopen("/proc/softirqs", "r");
	char line[8192];
	int n = 0;

	while (f && fgets(line, sizeof(line), f)) {
		char name[16], *p = strchr(line, ':');

		if (!p || sscanf(line, " %15[^:]", name) != 1 || strcmp(name, vec))
			continue;
		p++;
		for (char *end; n < MAX_CPU; n++, p = end) {
			v[n] = strtoul(p, &end, 10);
			if (end == p)
				break;
		}
	}
	if (f)
		fclose(f);
	return n;
}

int main(int argc, char **argv)
{
	int cpu = argc > 1 ? atoi(argv[1]) : 0;
	long count = argc > 2 ? atol(argv[2]) : 10000;
	unsigned long rx0[MAX_CPU], rx1[MAX_CPU];
	struct sockaddr_in addr = { .sin_family = AF_INET };
	socklen_t alen = sizeof(addr);
	struct rusage ru0, ru1;
	cpu_set_t set;
	char buf[64] = "ping";
	long got = 0;

	CPU_ZERO(&set);
	CPU_SET(cpu, &set);
	if (sched_setaffinity(0, sizeof(set), &set)) {
		perror("sched_setaffinity");
		return 1;
	}

	// Receiver: an ephemeral port on 127.0.0.1.
	int rx = socket(AF_INET, SOCK_DGRAM, 0);
	int tx = socket(AF_INET, SOCK_DGRAM, 0);

	addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	if (bind(rx, (struct sockaddr *)&addr, sizeof(addr)) ||
	    getsockname(rx, (struct sockaddr *)&addr, &alen)) {
		perror("bind");
		return 1;
	}

	int n = net_counts("NET_RX", rx0);

	// ANCHOR: send
	getrusage(RUSAGE_SELF, &ru0);
	for (long i = 0; i < count; i++) {
		// The datagram is delivered (NET_RX ran) before sendto() returns.
		sendto(tx, buf, 4, 0, (struct sockaddr *)&addr, sizeof(addr));
		if (recv(rx, buf, sizeof(buf), MSG_DONTWAIT) > 0)
			got++;
	}
	getrusage(RUSAGE_SELF, &ru1);
	net_counts("NET_RX", rx1);
	// ANCHOR_END: send

	printf("sent %ld datagrams from CPU %d, received %ld without waiting\n",
	       count, cpu, got);
	printf("NET_RX runs per CPU:");
	for (int c = 0; c < n; c++)
		printf(" %lu", rx1[c] - rx0[c]);
	printf("\n");
	printf("voluntary context switches: %ld\n", ru1.ru_nvcsw - ru0.ru_nvcsw);
	return 0;
}
