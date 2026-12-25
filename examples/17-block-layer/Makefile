# Chapter 17 examples: user-space programs -> build/, kernel module via kbuild.
KDIR   ?= /lib/modules/$(shell uname -r)/build
CFLAGS ?= -O2 -Wall -Wextra -g
B      := build
PROGS  := $(B)/dio_read $(B)/aio_plug $(B)/diskstat $(B)/blkwhere
obj-m  := sbd.o

all: $(PROGS) modules

$(B)/%: %.c devstat.h | $(B)
	$(CC) $(CFLAGS) -o $@ $<

$(B):
	mkdir -p $@

modules:
	$(MAKE) -C $(KDIR) M=$(CURDIR) modules

# Test data lives in build/: a 64 MiB file of random bytes.
$(B)/data.bin: | $(B)
	dd if=/dev/urandom of=$@ bs=1M count=64 status=none
	sync $@

test: $(PROGS) $(B)/data.bin
	./test.sh

clean:
	rm -rf $(B)
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean

.PHONY: all modules test clean
