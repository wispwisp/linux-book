# Examples for chapter 11 "Page cache, swap and reclaim".
# User-space programs go to build/, no kernel modules here.
CFLAGS ?= -O2 -Wall -Wextra -g
B      := build
PROGS  := $(B)/pcmap $(B)/mkfile $(B)/coldread $(B)/ratrace $(B)/mapread \
	  $(B)/dirty $(B)/swapout $(B)/thp

all: $(PROGS)

$(B)/%: %.c | $(B)
	$(CC) $(CFLAGS) -o $@ $<

$(B):
	mkdir -p $@

test: $(PROGS)
	./test.sh

clean:
	rm -rf $(B)

.PHONY: all test clean
