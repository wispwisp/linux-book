/*
 * bpfcount.c - eBPF without libbpf and without a compiler: a socket filter
 * written as raw instructions, loaded with bpf(2), attached to a UDP socket.
 * It counts packets and bytes per packet type (skb->pkt_type, 0..7) in an
 * array map, which we read from user space.
 *
 *   bpfcount        - load, attach, send 5 datagrams, print the counters
 *   bpfcount --hold - the same, then sleep 60 s to inspect it with bpftool
 *   bpfcount --bad  - the same program without the NULL check: the verifier
 *                     rejects it, and we print its log
 *
 * Exit code 77 means "bpf(2) is not permitted here".
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <linux/bpf.h>
#include <netinet/in.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <unistd.h>

// ANCHOR: macros
/* Instruction constructors, as in the kernel's include/linux/filter.h. */
#define INSN(c, d, s, o, i) \
	((struct bpf_insn){ .code = (c), .dst_reg = (d), .src_reg = (s), .off = (o), .imm = (i) })
#define MOV64_REG(d, s)      INSN(BPF_ALU64 | BPF_MOV | BPF_X, d, s, 0, 0)
#define MOV64_IMM(d, i)      INSN(BPF_ALU64 | BPF_MOV | BPF_K, d, 0, 0, i)
#define ADD64_IMM(d, i)      INSN(BPF_ALU64 | BPF_ADD | BPF_K, d, 0, 0, i)
#define LDX_W(d, s, o)       INSN(BPF_LDX | BPF_MEM | BPF_W, d, s, o, 0)
#define STX_W(d, s, o)       INSN(BPF_STX | BPF_MEM | BPF_W, d, s, o, 0)
#define ATOMIC_ADD64(d, s, o) INSN(BPF_STX | BPF_ATOMIC | BPF_DW, d, s, o, BPF_ADD)
#define JEQ_IMM(d, i, o)     INSN(BPF_JMP | BPF_JEQ | BPF_K, d, 0, o, i)
#define CALL(f)              INSN(BPF_JMP | BPF_CALL, 0, 0, 0, f)
#define EXIT()               INSN(BPF_JMP | BPF_EXIT, 0, 0, 0, 0)
/* A 64-bit immediate takes two slots; src_reg = BPF_PSEUDO_MAP_FD makes
 * the verifier replace the map fd with the address of the map. */
#define LD_MAP_FD(d, fd) \
	INSN(BPF_LD | BPF_DW | BPF_IMM, d, BPF_PSEUDO_MAP_FD, 0, fd), INSN(0, 0, 0, 0, 0)
// ANCHOR_END: macros

static long bpf(int cmd, union bpf_attr *attr)
{
	return syscall(SYS_bpf, cmd, attr, sizeof(*attr));
}

struct counters { uint64_t packets, bytes; };

static char log_buf[65536];

int main(int argc, char **argv)
{
	int bad = argc > 1 && strcmp(argv[1], "--bad") == 0;
	int hold = argc > 1 && strcmp(argv[1], "--hold") == 0;
	union bpf_attr attr;
	int map_fd, prog_fd;

// ANCHOR: map
	memset(&attr, 0, sizeof(attr));
	attr.map_type = BPF_MAP_TYPE_ARRAY;
	attr.key_size = sizeof(uint32_t);
	attr.value_size = sizeof(struct counters);
	attr.max_entries = 8;		/* PACKET_HOST .. PACKET_KERNEL */
	map_fd = bpf(BPF_MAP_CREATE, &attr);
	if (map_fd < 0) {
		int e = errno;

		fprintf(stderr, "BPF_MAP_CREATE: %s\n", strerror(e));
		return (e == EPERM || e == EACCES || e == ENOSYS) ? 77 : 1;
	}
// ANCHOR_END: map

// ANCHOR: prog
	struct bpf_insn prog[] = {
		MOV64_REG(BPF_REG_6, BPF_REG_1),	/* r6 = skb (context) */
		LDX_W(BPF_REG_7, BPF_REG_6, offsetof(struct __sk_buff, len)),
		LDX_W(BPF_REG_8, BPF_REG_6, offsetof(struct __sk_buff, pkt_type)),
		STX_W(BPF_REG_10, BPF_REG_8, -4),	/* key = pkt_type, on the stack */
		MOV64_REG(BPF_REG_2, BPF_REG_10),
		ADD64_IMM(BPF_REG_2, -4),		/* r2 = &key */
		LD_MAP_FD(BPF_REG_1, map_fd),		/* r1 = map */
		CALL(BPF_FUNC_map_lookup_elem),		/* r0 = &value or NULL */
		JEQ_IMM(BPF_REG_0, 0, 3),		/* if (!r0) goto out */
		MOV64_IMM(BPF_REG_1, 1),
		ATOMIC_ADD64(BPF_REG_0, BPF_REG_1, 0),	/* value->packets += 1 */
		ATOMIC_ADD64(BPF_REG_0, BPF_REG_7, 8),	/* value->bytes += len */
		MOV64_REG(BPF_REG_0, BPF_REG_7),	/* out: keep the whole packet */
		EXIT(),
	};
	if (bad)	/* drop the NULL check: put a harmless r1 = 1 in its place */
		prog[9] = MOV64_IMM(BPF_REG_1, 1);
// ANCHOR_END: prog

// ANCHOR: load
	memset(&attr, 0, sizeof(attr));
	attr.prog_type = BPF_PROG_TYPE_SOCKET_FILTER;
	attr.insns = (uintptr_t)prog;
	attr.insn_cnt = sizeof(prog) / sizeof(prog[0]);
	attr.license = (uintptr_t)"GPL";
	if (bad) {	/* a log buffer requires log_level > 0, else EINVAL */
		attr.log_buf = (uintptr_t)log_buf;
		attr.log_size = sizeof(log_buf);
		attr.log_level = 1;
	}
	strcpy(attr.prog_name, "count_udp");
	prog_fd = bpf(BPF_PROG_LOAD, &attr);
	if (prog_fd < 0) {
		printf("BPF_PROG_LOAD: %s\n%s", strerror(errno), log_buf);
		return bad ? 0 : 1;
	}
// ANCHOR_END: load
	if (bad) {
		printf("the verifier accepted a program it should reject\n");
		return 1;
	}
	printf("program loaded: %u instructions, prog fd %d, map fd %d\n",
	       attr.insn_cnt, prog_fd, map_fd);

// ANCHOR: attach
	struct sockaddr_in addr = { .sin_family = AF_INET,
				    .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
	socklen_t alen = sizeof(addr);
	int rx = socket(AF_INET, SOCK_DGRAM, 0), tx = socket(AF_INET, SOCK_DGRAM, 0);
	char buf[100] = { 0 };

	if (bind(rx, (struct sockaddr *)&addr, sizeof(addr)) ||
	    getsockname(rx, (struct sockaddr *)&addr, &alen) ||
	    setsockopt(rx, SOL_SOCKET, SO_ATTACH_BPF, &prog_fd, sizeof(prog_fd))) {
		perror("socket setup");
		return 1;
	}
	for (int i = 0; i < 5; i++) {
		sendto(tx, buf, sizeof(buf), 0, (struct sockaddr *)&addr, sizeof(addr));
		recv(rx, buf, sizeof(buf), 0);
	}
// ANCHOR_END: attach

// ANCHOR: lookup
	uint32_t key = 0;	/* PACKET_HOST: addressed to this host */
	struct counters c;

	memset(&attr, 0, sizeof(attr));
	attr.map_fd = map_fd;
	attr.key = (uintptr_t)&key;
	attr.value = (uintptr_t)&c;
	if (bpf(BPF_MAP_LOOKUP_ELEM, &attr)) {
		perror("BPF_MAP_LOOKUP_ELEM");
		return 1;
	}
	printf("PACKET_HOST packets: %llu, bytes: %llu\n",
	       (unsigned long long)c.packets, (unsigned long long)c.bytes);
// ANCHOR_END: lookup
	if (hold) {
		fflush(stdout);
		sleep(60);	/* the program and the map live while fds are open */
	}
	return c.packets == 5 ? 0 : 1;
}
