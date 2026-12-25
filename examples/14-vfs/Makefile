# Examples for chapter 14 "VFS".
# User-space programs go to build/, the kernel module is built by kbuild.
KDIR   ?= /lib/modules/$(shell uname -r)/build
CFLAGS ?= -O2 -Wall -Wextra -g
B      := build
PROGS  := $(B)/names $(B)/negdent $(B)/fdtable $(B)/fdsize $(B)/resolve $(B)/symloop \
          $(B)/walkcost $(B)/rwpath $(B)/mntinfo
obj-m  := hellofs.o

all: $(PROGS) modules

$(B)/%: %.c | $(B)
	$(CC) $(CFLAGS) -o $@ $<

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
