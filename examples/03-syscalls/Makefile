# Examples for chapter 03 "System calls".
# User-space programs go to build/; sysdef_demo.c is preprocessed via kbuild.
KDIR   ?= /lib/modules/$(shell uname -r)/build
CFLAGS ?= -O2 -Wall -Wextra -g
B      := build
PROGS  := $(B)/raw_syscall $(B)/clobber $(B)/syscall_cost $(B)/vdso_dump \
          $(B)/vdso_call $(B)/mini_strace $(B)/privileged $(B)/libc_write $(B)/clock_kinds $(B)/seccomp_filter $(B)/nolibc_hello \
          $(B)/libc_hello_static
# sysdef_demo.c is only preprocessed by kbuild, never linked into a module:
# the result shows what SYSCALL_DEFINE3() turns into.
obj-m  := sysdef_demo.o

all: $(PROGS) $(B)/sysdef_demo.i

$(B)/sysdef_demo.i: sysdef_demo.c | $(B)
	$(MAKE) -C $(KDIR) M=$(CURDIR) sysdef_demo.i
	mv sysdef_demo.i $@

$(B)/%: %.c | $(B)
	$(CC) $(CFLAGS) -o $@ $<

# A libc-free static binary: no crt files, no stack protector (needs TLS).
$(B)/nolibc_hello: nolibc_hello.c | $(B)
	$(CC) -O2 -Wall -Wextra -static -nostdlib -fno-stack-protector -o $@ $<

# The same program with glibc, also static: compare size and syscalls.
$(B)/libc_hello_static: libc_hello.c | $(B)
	$(CC) $(CFLAGS) -static -o $@ $<

# Syscall number -> name table, from the __NR_* macros of the uapi headers.
$(B)/syscall_names.h: | $(B)
	printf '#include <asm/unistd_64.h>\n' | $(CC) -E -dM -x c - | \
	  awk '/^#define __NR_[a-z0-9_]+ [0-9]+$$/ { sub("__NR_", "", $$2); \
	       printf "\t[%s] = \"%s\",\n", $$3, $$2 }' > $@.tmp
	{ echo 'static const char *const names[] = {'; cat $@.tmp; echo '};'; } > $@
	rm -f $@.tmp

$(B)/mini_strace: mini_strace.c $(B)/syscall_names.h | $(B)
	$(CC) $(CFLAGS) -I$(B) -o $@ $<

$(B):
	mkdir -p $@

test: all
	./test.sh

clean:
	rm -rf $(B)
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean

.PHONY: all test clean
