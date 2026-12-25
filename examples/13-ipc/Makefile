# Examples for chapter 13 "Inter-process communication".
# User-space programs go to build/; there are no kernel modules here.
CFLAGS ?= -O2 -Wall -Wextra -g
B      := build
PROGS  := $(B)/pipecap $(B)/pipeatomic $(B)/boundaries $(B)/fdpass $(B)/peercred \
          $(B)/shmposix $(B)/memfd $(B)/psync \
          $(B)/sysvshm $(B)/sysvsem $(B)/sysvmsg $(B)/psem $(B)/pmq $(B)/efd $(B)/ipcbench

all: $(PROGS)

$(B)/%: %.c | $(B)
	$(CC) $(CFLAGS) -o $@ $< -lpthread -lrt

$(B):
	mkdir -p $@

test: $(PROGS)
	./test.sh

clean:
	rm -rf $(B)

.PHONY: all test clean
