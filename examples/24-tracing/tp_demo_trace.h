/* SPDX-License-Identifier: GPL-2.0 */
/*
 * tp_demo_trace.h - a trace event of our own. This header is included
 * several times: once normally (declarations) and once more from
 * define_trace.h with TRACE_EVENT redefined, which generates the code.
 */
#undef TRACE_SYSTEM
#define TRACE_SYSTEM tp_demo

#if !defined(_TP_DEMO_TRACE_H) || defined(TRACE_HEADER_MULTI_READ)
#define _TP_DEMO_TRACE_H

#include <linux/tracepoint.h>

// ANCHOR: event
TRACE_EVENT(tp_demo_tick,

	TP_PROTO(unsigned int count, unsigned long jiffies_delta),

	TP_ARGS(count, jiffies_delta),

	/* The layout of the record in the ring buffer. */
	TP_STRUCT__entry(
		__field(unsigned int,	count)
		__field(unsigned long,	delta)
	),

	/* Runs only when the event is enabled: fill the record. */
	TP_fast_assign(
		__entry->count = count;
		__entry->delta = jiffies_delta;
	),

	/* How the "trace" file prints the record. */
	TP_printk("count=%u delta=%lu", __entry->count, __entry->delta)
);
// ANCHOR_END: event

#endif /* _TP_DEMO_TRACE_H */

/* This part must be outside the include guard. */
#undef TRACE_INCLUDE_PATH
#undef TRACE_INCLUDE_FILE
#define TRACE_INCLUDE_PATH .
#define TRACE_INCLUDE_FILE tp_demo_trace
#include <trace/define_trace.h>
