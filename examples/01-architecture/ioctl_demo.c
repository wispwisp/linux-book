/* ioctl(): device-specific requests through a file descriptor. */
#include <errno.h>
#include <linux/fs.h>
#include <net/if.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

// ANCHOR: decode
/* Split a request number into the fields defined by <asm-generic/ioctl.h>. */
static void decode(const char *name, unsigned long req)
{
	const char *dir[] = { "none", "write", "read", "read|write" };

	printf("%-15s = 0x%08lx: dir=%-10s type=0x%02lx nr=%3lu size=%lu\n", name, req,
	       dir[_IOC_DIR(req)], _IOC_TYPE(req), _IOC_NR(req), _IOC_SIZE(req));
}
// ANCHOR_END: decode

int main(void)
{
	// ANCHOR: requests
	int p[2], n = 0, s;
	struct ifreq ifr;

	/* FIONREAD on a pipe: how many bytes are waiting to be read. */
	if (pipe(p) < 0 || write(p[1], "hello", 5) != 5)
		return 1;
	if (ioctl(p[0], FIONREAD, &n) < 0)
		return 1;
	printf("FIONREAD on a pipe: %d bytes\n", n);

	/* The same request on a socket means something else for each driver. */
	s = socket(AF_INET, SOCK_DGRAM, 0);
	memset(&ifr, 0, sizeof(ifr));
	strncpy(ifr.ifr_name, "lo", IFNAMSIZ - 1);
	if (ioctl(s, SIOCGIFMTU, &ifr) < 0)
		return 1;
	printf("SIOCGIFMTU lo: mtu %d\n", ifr.ifr_mtu);

	/* An unknown request: the driver has no idea what to do with it. */
	if (ioctl(p[0], BLKGETSIZE64, &n) < 0)
		printf("BLKGETSIZE64 on a pipe: %s\n", strerror(errno));
	// ANCHOR_END: requests

	decode("FIONREAD", FIONREAD);
	decode("SIOCGIFMTU", SIOCGIFMTU);
	decode("BLKSSZGET", BLKSSZGET);
	decode("BLKGETSIZE64", BLKGETSIZE64);
	decode("FS_IOC_GETFLAGS", FS_IOC_GETFLAGS);
	return 0;
}
