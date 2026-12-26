// ioctlnum: decode ioctl command numbers into the four fields of the
// _IOC() encoding: direction, type ("magic"), number and argument size.
#include <linux/fs.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <termios.h>
#include "membuf_ioctl.h"

static const char *dir_name(unsigned int dir)
{
	switch (dir) {
	case _IOC_NONE:			return "none";
	case _IOC_READ:			return "read";
	case _IOC_WRITE:		return "write";
	case _IOC_READ | _IOC_WRITE:	return "rw";
	}
	return "?";
}

// ANCHOR: show
static void show(const char *name, unsigned long cmd)
{
	unsigned int type = _IOC_TYPE(cmd);

	printf("%-22s 0x%08lx  dir %-5s type 0x%02x '%c'  nr %3u  size %4u\n",
	       name, cmd, dir_name(_IOC_DIR(cmd)), type,
	       type >= 0x20 && type < 0x7f ? type : '.', _IOC_NR(cmd), _IOC_SIZE(cmd));
}
// ANCHOR_END: show

#define SHOW(c) show(#c, c)

int main(void)
{
	SHOW(MEMBUF_IOC_CLEAR);
	SHOW(MEMBUF_IOC_GET_STATS);
	SHOW(MEMBUF_IOC_SET_LIMIT);
	SHOW(BLKGETSIZE64);
	SHOW(FS_IOC_GETFLAGS);
	SHOW(FICLONE);
	SHOW(TCGETS);
	SHOW(FIONREAD);
	return 0;
}
