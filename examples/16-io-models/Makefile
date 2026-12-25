# Examples for chapter 16 "I/O models".
# User-space programs go to build/; io_uring examples link with liburing.
CFLAGS ?= -O2 -Wall -Wextra -g
B      := build
LDLIBS_epollherd := -pthread
LDLIBS_uring_cat := -luring
PROGS  := $(B)/blockread $(B)/nonblock $(B)/pollscale \
          $(B)/pollfile $(B)/epollclose $(B)/epollet $(B)/epollherd \
          $(B)/sigio $(B)/uring_raw $(B)/uring_cat

all: $(PROGS)

$(B)/%: %.c | $(B)
	$(CC) $(CFLAGS) -o $@ $< $(LDLIBS_$*)

$(B):
	mkdir -p $@

test: $(PROGS)
	./test.sh

clean:
	rm -rf $(B)

.PHONY: all test clean
