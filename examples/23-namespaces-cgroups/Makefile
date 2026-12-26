# Examples for chapter 23: namespaces and cgroups v2.
CFLAGS ?= -O2 -Wall -Wextra -g
B      := build
PROGS  := $(B)/nsinfo $(B)/nsexec $(B)/cginfo $(B)/memhog $(B)/spawn \
          $(B)/spin $(B)/minicontainer

all: $(PROGS)

$(B)/%: %.c | $(B)
	$(CC) $(CFLAGS) -o $@ $<

$(B):
	mkdir -p $@

test: $(PROGS)
	./test.sh $(B)

clean:
	rm -rf $(B)

.PHONY: all test clean
