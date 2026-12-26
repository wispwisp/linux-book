/* capnames.h - capability names indexed by bit number (CAP_LAST_CAP = 40). */
#ifndef CAPNAMES_H
#define CAPNAMES_H

#include <stdint.h>
#include <stdio.h>

static const char *const cap_names[] = {
	"chown", "dac_override", "dac_read_search", "fowner", "fsetid",
	"kill", "setgid", "setuid", "setpcap", "linux_immutable",
	"net_bind_service", "net_broadcast", "net_admin", "net_raw",
	"ipc_lock", "ipc_owner", "sys_module", "sys_rawio", "sys_chroot",
	"sys_ptrace", "sys_pacct", "sys_admin", "sys_boot", "sys_nice",
	"sys_resource", "sys_time", "sys_tty_config", "mknod", "lease",
	"audit_write", "audit_control", "setfcap", "mac_override",
	"mac_admin", "syslog", "wake_alarm", "block_suspend", "audit_read",
	"perfmon", "bpf", "checkpoint_restore",
};

#define NCAPS ((int)(sizeof(cap_names) / sizeof(cap_names[0])))

/* Print a 64-bit capability mask as a comma-separated list of names. */
static inline void print_caps(uint64_t mask)
{
	int first = 1;

	if (mask == 0) {
		printf("(none)");
		return;
	}
	for (int i = 0; i < 64; i++) {
		if (!(mask & (1ULL << i)))
			continue;
		if (i < NCAPS)
			printf("%s%s", first ? "" : ",", cap_names[i]);
		else
			printf("%scap_%d", first ? "" : ",", i);
		first = 0;
	}
}

#endif
