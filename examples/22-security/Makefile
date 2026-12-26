# Examples for chapter 22: credentials, DAC, capabilities, LSM, seccomp.
CFLAGS ?= -O2 -Wall -Wextra -g
B      := build
PROGS  := $(B)/ids $(B)/dac $(B)/caps $(B)/seccomp_run $(B)/seccomp_actions \
          $(B)/seccomp_notify $(B)/landlock_run

all: $(PROGS)

$(B)/%: %.c capnames.h | $(B)
	$(CC) $(CFLAGS) -o $@ $<

# The supervisor and the target are two threads of one process.
$(B)/seccomp_notify: seccomp_notify.c | $(B)
	$(CC) $(CFLAGS) -pthread -o $@ $<

$(B):
	mkdir -p $@

test: $(PROGS)
	./test.sh $(B)

clean:
	rm -rf $(B)

.PHONY: all test clean
