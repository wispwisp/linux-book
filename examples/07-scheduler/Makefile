# Examples for chapter 07 "Scheduler".
# User-space programs go to build/. No kernel modules in this chapter.
CFLAGS ?= -O2 -Wall -Wextra -g
LDLIBS := -pthread
B      := build
PROGS  := $(B)/sched_attr $(B)/nice_share $(B)/pingpong $(B)/wakeup_lat \
          $(B)/affinity $(B)/balance $(B)/rt_hog $(B)/dl_task

all: $(PROGS)

$(B)/%: %.c sched_util.h | $(B)
	$(CC) $(CFLAGS) -o $@ $< $(LDLIBS)

$(B):
	mkdir -p $@

test: all
	./test.sh

clean:
	rm -rf $(B)

.PHONY: all test clean
