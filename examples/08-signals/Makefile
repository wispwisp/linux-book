# Examples for chapter 08 "Signals".
# User-space programs go to build/. No kernel modules in this chapter.
CFLAGS ?= -O2 -Wall -Wextra -g
B      := build
PROGS  := $(B)/sigstate $(B)/coalesce $(B)/defaults $(B)/frame $(B)/eintr \
          $(B)/stopcont $(B)/rtqueue $(B)/altstack $(B)/sigwait_thread \
          $(B)/sigfd

all: $(PROGS)

$(B)/%: %.c | $(B)
	$(CC) $(CFLAGS) -o $@ $< -lpthread

$(B):
	mkdir -p $@

test: all
	./test.sh

clean:
	rm -rf $(B)

.PHONY: all test clean
