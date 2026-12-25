# Examples for chapter 12 "Kernel synchronization".
# User-space programs go to build/, kernel modules are built via kbuild.
KDIR   ?= /lib/modules/$(shell uname -r)/build
CFLAGS ?= -O2 -Wall -Wextra -g
B      := build
PROGS  := $(B)/race $(B)/atomcost $(B)/spin $(B)/sb $(B)/rcutoy

obj-m  := ctxmod.o abbamod.o lockmod.o rcumod.o

all: $(PROGS) modules

$(B)/%: %.c | $(B)
	$(CC) $(CFLAGS) -pthread -o $@ $<

$(B):
	mkdir -p $@

modules:
	$(MAKE) -C $(KDIR) M=$(CURDIR) modules

test: $(PROGS)
	./test.sh

clean:
	rm -rf $(B)
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean

.PHONY: all modules test clean
