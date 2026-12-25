# Examples for chapter 10 "Memory allocators".
# User-space programs go to build/, the kernel module is built via kbuild.
KDIR   ?= /lib/modules/$(shell uname -r)/build
CFLAGS ?= -O2 -Wall -Wextra -g
B      := build
PROGS  := $(B)/buddysim $(B)/buddyfill $(B)/slabgrow $(B)/chunks $(B)/tcache \
	  $(B)/threshold $(B)/arenas $(B)/trim $(B)/promise

obj-m  := allocmod.o

all: $(PROGS) modules

$(B)/arenas: arenas.c | $(B)
	$(CC) $(CFLAGS) -pthread -o $@ $<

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
