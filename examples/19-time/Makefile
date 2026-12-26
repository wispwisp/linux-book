# Examples for chapter 19 "Time and timers".
# User-space programs go to build/, kernel modules are built via kbuild.
KDIR   ?= /lib/modules/$(shell uname -r)/build
CFLAGS ?= -O2 -Wall -Wextra -g
B      := build
PROGS  := $(B)/clocks $(B)/clockcost $(B)/multshift $(B)/ntpstate $(B)/tickgap $(B)/wheel \
          $(B)/sleepjitter $(B)/posixtimer $(B)/tfd $(B)/tfdcancel
obj-m  := wheeltimer.o hrprobe.o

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
