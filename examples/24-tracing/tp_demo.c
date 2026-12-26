// SPDX-License-Identifier: GPL-2.0
/*
 * tp_demo.c - a module with its own tracepoint: a delayed work fires
 * trace_tp_demo_tick() once a second. The event appears in tracefs as
 * events/tp_demo/tp_demo_tick.
 */
#include <linux/module.h>
#include <linux/workqueue.h>
#include <linux/jiffies.h>

/* Exactly one .c file defines CREATE_TRACE_POINTS: it gets the code. */
#define CREATE_TRACE_POINTS
#include "tp_demo_trace.h"

static struct delayed_work tick_work;
static unsigned int count;
static unsigned long last;

// ANCHOR: fire
static void tick(struct work_struct *w)
{
	unsigned long now = jiffies;

	/* A NOP unless someone enabled the event (static key). */
	trace_tp_demo_tick(++count, now - last);
	last = now;
	schedule_delayed_work(&tick_work, HZ);
}
// ANCHOR_END: fire

static int __init tp_demo_init(void)
{
	INIT_DELAYED_WORK(&tick_work, tick);
	last = jiffies;
	schedule_delayed_work(&tick_work, HZ);
	return 0;
}

static void __exit tp_demo_exit(void)
{
	cancel_delayed_work_sync(&tick_work);
}

module_init(tp_demo_init);
module_exit(tp_demo_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("A module with its own trace event");
