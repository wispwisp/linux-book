# Examples for chapter 20 "Modules and drivers".
# User-space programs go to build/, kernel modules are built via kbuild.
KDIR   ?= /lib/modules/$(shell uname -r)/build
CFLAGS ?= -O2 -Wall -Wextra -g
B      := build
PROGS  := $(B)/membufctl $(B)/ioctlnum $(B)/devinfo $(B)/uevmon
obj-m  := hello.o hellouser.o membuf.o proclog.o kobjdemo.o platdev.o platdrv.o

all: $(PROGS) modules

$(B)/%: %.c membuf_ioctl.h | $(B)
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
