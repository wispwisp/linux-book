# Examples for chapter 09 "Virtual memory".
# User-space programs go to build/, the kernel module is built via kbuild.
KDIR   ?= /lib/modules/$(shell uname -r)/build
CFLAGS ?= -O2 -Wall -Wextra -g
B      := build
PROGS  := $(B)/sameaddr $(B)/faultinfo $(B)/vsplit $(B)/ptcost $(B)/tlbbench $(B)/layout $(B)/vmasplit $(B)/demand $(B)/filefault $(B)/sigbus $(B)/overcommit $(B)/mapkinds $(B)/pagemap $(B)/target

obj-m  := ptwalk.o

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
