# Examples for chapter 24 "Tracing and observability".
# User-space programs go to build/, kernel modules are built via kbuild.
KDIR   ?= /lib/modules/$(shell uname -r)/build
CFLAGS ?= -O2 -Wall -Wextra -g
B      := build
PROGS  := $(B)/minift $(B)/target $(B)/bptrace $(B)/perfcount \
          $(B)/perfsample $(B)/bpfcount
obj-m  := tp_demo.o kp_demo.o
# tp_demo_trace.h is included by define_trace.h from this directory.
CFLAGS_tp_demo.o := -I$(src)

all: $(PROGS) modules

$(B)/%: %.c | $(B)
	$(CC) $(CFLAGS) -o $@ $<

# minift: instrument like the kernel does (CC_FLAGS_FTRACE), but link
# without -pg so that gcc does not add its own gprof runtime.
$(B)/minift.o: minift.c | $(B)
	$(CC) $(CFLAGS) -pg -mfentry -mrecord-mcount -c -o $@ $<

$(B)/ft_tramp.o: ft_tramp.S | $(B)
	$(CC) -c -o $@ $<

$(B)/minift: $(B)/minift.o $(B)/ft_tramp.o
	$(CC) -no-pie -rdynamic -o $@ $^

# perfsample resolves sample addresses with dladdr().
$(B)/perfsample: perfsample.c | $(B)
	$(CC) $(CFLAGS) -rdynamic -o $@ $<

$(B):
	mkdir -p $@

modules:
	$(MAKE) -C $(KDIR) M=$(CURDIR) modules

test: $(PROGS)
	./test.sh $(B)

clean:
	rm -rf $(B)
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean

.PHONY: all modules test clean
