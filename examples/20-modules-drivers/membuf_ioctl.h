/* SPDX-License-Identifier: GPL-2.0 */
/*
 * membuf_ioctl.h: the ioctl interface of the membuf driver. The same header
 * is included by the kernel module and by the user-space tool, so both
 * sides agree on command numbers and on the layout of the argument.
 */
#ifndef MEMBUF_IOCTL_H
#define MEMBUF_IOCTL_H

#include <linux/ioctl.h>
#include <linux/types.h>

// ANCHOR: ioctl
/* Counters kept per device; returned by MEMBUF_IOC_GET_STATS. */
struct membuf_stats {
	__u64 opens;
	__u64 reads;
	__u64 writes;
	__u64 bytes_read;
	__u64 bytes_written;
	__u32 used;	/* bytes currently stored */
	__u32 limit;	/* bytes the device accepts */
};

#define MEMBUF_IOC_MAGIC 'M'

/* Drop the contents: no argument. */
#define MEMBUF_IOC_CLEAR	_IO(MEMBUF_IOC_MAGIC, 0)
/* Kernel writes struct membuf_stats to the user buffer. */
#define MEMBUF_IOC_GET_STATS	_IOR(MEMBUF_IOC_MAGIC, 1, struct membuf_stats)
/* Kernel reads a __u32 with the new limit from the user buffer. */
#define MEMBUF_IOC_SET_LIMIT	_IOW(MEMBUF_IOC_MAGIC, 2, __u32)
// ANCHOR_END: ioctl

#endif
