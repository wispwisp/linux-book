# Examples for chapter 06 "Threads".
# User-space programs go to build/. No kernel modules in this chapter.
CFLAGS ?= -O2 -Wall -Wextra -g
B      := build
PROGS  := $(B)/raw_thread $(B)/named_threads $(B)/leader_exit $(B)/exec_thread \
          $(B)/signal_target $(B)/create_join $(B)/thread_stack $(B)/stack_overflow \
          $(B)/tls_layout $(B)/futex_basics $(B)/futex_mutex $(B)/futex_cond \
          $(B)/robust_mutex $(B)/create_cost $(B)/raw_process
# The same TLS access compiled with three TLS models, plus linker relaxation.
TLS    := $(B)/tls_global-dynamic.o $(B)/tls_initial-exec.o $(B)/tls_local-exec.o \
          $(B)/libtls_gd.so $(B)/libtls_ie.so $(B)/tls_relaxed

all: $(PROGS) $(TLS)

$(B)/%: %.c | $(B)
	$(CC) $(CFLAGS) -o $@ $<

# raw_thread without CLONE_THREAD and CLONE_SIGHAND (lab 1).
$(B)/raw_process: raw_thread.c | $(B)
	$(CC) $(CFLAGS) -DNO_THREAD_GROUP -o $@ $<

$(B)/tls_global-dynamic.o $(B)/tls_initial-exec.o: $(B)/tls_%.o: tls_lib.c | $(B)
	$(CC) -O2 -Wall -Wextra -fPIC -ftls-model=$* -c -o $@ $<

$(B)/tls_local-exec.o: tls_lib.c | $(B)
	$(CC) -O2 -Wall -Wextra -c -o $@ $<

$(B)/libtls_gd.so: $(B)/tls_global-dynamic.o
	$(CC) -shared -o $@ $<

$(B)/libtls_ie.so: $(B)/tls_initial-exec.o
	$(CC) -shared -o $@ $<

# A library-style object linked into an executable: the linker relaxes GD to LE.
$(B)/tls_relaxed: tls_main.c $(B)/tls_global-dynamic.o
	$(CC) -O2 -Wall -Wextra -o $@ $^

$(B):
	mkdir -p $@

test: all
	./test.sh

clean:
	rm -rf $(B)

.PHONY: all test clean
