# Examples for chapter 05 "Processes".
# User-space programs go to build/; tasks_mod.ko is a kernel module (kbuild).
KDIR   ?= /lib/modules/$(shell uname -r)/build
CFLAGS ?= -O2 -Wall -Wextra -g
B      := build
PROGS  := $(B)/fork_twice $(B)/task_states $(B)/clone_flags $(B)/spawn_true $(B)/cow_cost \
          $(B)/exec_keep $(B)/show_args $(B)/script.sh $(B)/stack_dump \
          $(B)/wait_status $(B)/subreaper $(B)/pidfd_wait $(B)/mini_ps
obj-m  := tasks_mod.o

all: $(PROGS) modules

$(B)/%: %.c | $(B)
	$(CC) $(CFLAGS) -o $@ $<

$(B):
	mkdir -p $@

# A script whose interpreter is our own show_args: the kernel's binfmt_script
# splits the "#!" line, so we can see what it passes to the interpreter.
$(B)/script.sh: $(B)/show_args
	printf '#!%s  -x  --verbose\necho never runs\n' "$(CURDIR)/$(B)/show_args" > $@
	chmod +x $@

modules:
	$(MAKE) -C $(KDIR) M=$(CURDIR) modules

test: $(PROGS)
	./test.sh

clean:
	rm -rf $(B)
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean

.PHONY: all modules test clean
