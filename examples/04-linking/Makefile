# Examples for chapter 04 "Linking and libraries".
# User-space programs are built into build/; object files are kept on purpose:
# the chapter inspects them with readelf, objdump and nm.
# relmod.ko is a kernel module built via kbuild: the kernel links it itself.
KDIR   ?= /lib/modules/$(shell uname -r)/build
CFLAGS ?= -O2 -Wall -Wextra
B      := build
obj-m  := relmod.o

PROGS := $(B)/hello $(B)/sections $(B)/sections_hook $(B)/mini_readelf \
         $(B)/pointers_pie $(B)/pointers_nopie \
         $(B)/libvec.a $(B)/vec_static $(B)/vec_full_static $(B)/dup_def.o \
         $(B)/libvec.so $(B)/vec_now $(B)/vec_lazy \
         $(B)/libcounter.so $(B)/libcounter_sym.so $(B)/counter_pie.o $(B)/counter_main \
         $(B)/got_watch_lazy $(B)/got_watch_now $(B)/auxv \
         $(B)/app/bin/where_runpath $(B)/app/bin/where_rpath $(B)/app/bin/where_plain \
         $(B)/other/libwhere.so $(B)/interpose $(B)/symbolic/libsecond.so \
         $(B)/plugin_upper.so $(B)/plugin_count.so $(B)/plugin_host $(B)/plugin_host_noexport \
         $(B)/preload_open.so $(B)/fopen_demo \
         $(B)/calc1/libcalc.so.1 $(B)/calc2/libcalc.so.1 $(B)/calc_old $(B)/calc_new

all: $(PROGS) modules

modules:
	$(MAKE) -C $(KDIR) M=$(CURDIR) modules

$(B):
	mkdir -p $@

$(B)/%.o: %.c | $(B)
	$(CC) $(CFLAGS) -c -o $@ $<

$(B)/hello: hello.c | $(B)
	$(CC) $(CFLAGS) -o $@ $<

$(B)/mini_readelf: mini_readelf.c | $(B)
	$(CC) $(CFLAGS) -g -o $@ $<

# --- ELF sections, symbols and relocations ---------------------------------
$(B)/sections: $(B)/sections.o $(B)/elsewhere.o
	$(CC) -Wl,-Map=$@.map -o $@ $^

# A strong hook() overrides the weak one.
$(B)/sections_hook: $(B)/sections.o $(B)/elsewhere.o $(B)/strong_hook.o
	$(CC) -o $@ $^

# Pointer in data: R_X86_64_64 -> R_X86_64_RELATIVE in a PIE.
$(B)/pointers_pie: $(B)/pointers.o
	$(CC) -o $@ $^

$(B)/pointers_nopie: pointers.c | $(B)
	$(CC) $(CFLAGS) -no-pie -fno-pie -o $@ $<

# --- static library ----------------------------------------------------------
VEC_OBJS := $(B)/vec_dot.o $(B)/vec_norm.o $(B)/vec_scale.o

$(B)/vec_%.o: libvec/vec_%.c | $(B)
	$(CC) $(CFLAGS) -c -o $@ $<

$(B)/libvec.a: $(VEC_OBJS)
	rm -f $@
	ar rcs $@ $^

# The library must come after the object that uses it, libm after libvec.
$(B)/vec_static: $(B)/vec_main.o $(B)/libvec.a
	$(CC) -o $@ $(B)/vec_main.o -L$(B) -lvec -lm

$(B)/vec_full_static: $(B)/vec_main.o $(B)/libvec.a
	$(CC) -static -o $@ $(B)/vec_main.o -L$(B) -lvec -lm

# --- shared library ----------------------------------------------------------
$(B)/%.pic.o: libvec/%.c | $(B)
	$(CC) $(CFLAGS) -fPIC -c -o $@ $<

# Real file libvec.so.1.0, soname libvec.so.1, link-time name libvec.so.
$(B)/libvec.so: $(B)/vec_dot.pic.o $(B)/vec_norm.pic.o $(B)/vec_scale.pic.o
	$(CC) -shared -Wl,-soname,libvec.so.1 -o $(B)/libvec.so.1.0 $^ -lm
	ln -sf libvec.so.1.0 $(B)/libvec.so.1
	ln -sf libvec.so.1 $@

$(B)/vec_now: $(B)/vec_main.o $(B)/libvec.so
	$(CC) -o $@ $(B)/vec_main.o -L$(B) -lvec -lm

$(B)/vec_lazy: $(B)/vec_main.o $(B)/libvec.so
	$(CC) -o $@ $(B)/vec_main.o -L$(B) -lvec -lm -Wl,-z,lazy

$(B)/got_watch_lazy: $(B)/got_watch.o $(B)/libvec.so
	$(CC) -o $@ $(B)/got_watch.o -L$(B) -lvec -Wl,-z,lazy

$(B)/got_watch_now: $(B)/got_watch.o $(B)/libvec.so
	$(CC) -o $@ $(B)/got_watch.o -L$(B) -lvec

# PIC: default (-fPIE) code cannot go into a shared object, -fPIC can.
$(B)/counter_pie.o: counter.c | $(B)
	$(CC) $(CFLAGS) -c -o $@ $<

$(B)/counter_pic.o: counter.c | $(B)
	$(CC) $(CFLAGS) -fPIC -c -o $@ $<

$(B)/libcounter.so: $(B)/counter_pic.o
	$(CC) -shared -o $@ $^

$(B)/libcounter_sym.so: $(B)/counter_pic.o
	$(CC) -shared -Wl,-Bsymbolic -o $@ $^

# Copy relocation: the executable reads a variable of the library.
$(B)/counter_main: $(B)/counter_main.o $(B)/libcounter.so
	$(CC) -o $@ $(B)/counter_main.o -L$(B) -lcounter

$(B)/auxv: auxv.c | $(B)
	$(CC) $(CFLAGS) -o $@ $<

# --- library search: RUNPATH, RPATH, LD_LIBRARY_PATH -----------------------
$(B)/app/lib/libwhere.so: where.c
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -fPIC -shared -DWHERE='"app/lib (RPATH or RUNPATH)"' -o $@ $<

$(B)/other/libwhere.so: where.c
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -fPIC -shared -DWHERE='"other (LD_LIBRARY_PATH)"' -o $@ $<

$(B)/app/bin/where_runpath: where_main.c $(B)/app/lib/libwhere.so
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -o $@ $< -L$(B)/app/lib -lwhere -Wl,-rpath,'$$ORIGIN/../lib'

$(B)/app/bin/where_rpath: where_main.c $(B)/app/lib/libwhere.so
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -o $@ $< -L$(B)/app/lib -lwhere -Wl,-rpath,'$$ORIGIN/../lib' \
		-Wl,--disable-new-dtags

$(B)/app/bin/where_plain: where_main.c $(B)/app/lib/libwhere.so
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -o $@ $< -L$(B)/app/lib -lwhere

# --- symbol lookup order, interposition, constructors -----------------------
$(B)/lib%.so: interpose_%.c | $(B)
	$(CC) $(CFLAGS) -fPIC -shared -o $@ $<

$(B)/symbolic/libsecond.so: interpose_second.c
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -fPIC -shared -Wl,-Bsymbolic -o $@ $<

$(B)/interpose: interpose_main.c $(B)/libfirst.so $(B)/libsecond.so
	$(CC) $(CFLAGS) -o $@ $< -L$(B) -lfirst -lsecond -Wl,-rpath,'$$ORIGIN'

# --- dlopen: plugins call back into the host --------------------------------
$(B)/plugin_%.so: plugin_%.c plugin.h | $(B)
	$(CC) $(CFLAGS) -fPIC -shared -o $@ $<

$(B)/plugin_host: plugin_host.c plugin.h | $(B)
	$(CC) $(CFLAGS) -rdynamic -o $@ $<

$(B)/plugin_host_noexport: plugin_host.c plugin.h | $(B)
	$(CC) $(CFLAGS) -o $@ $<

# --- LD_PRELOAD --------------------------------------------------------------
$(B)/preload_open.so: preload_open.c | $(B)
	$(CC) $(CFLAGS) -fPIC -shared -o $@ $<

$(B)/fopen_demo: fopen_demo.c | $(B)
	$(CC) $(CFLAGS) -o $@ $<

# --- symbol versions: same soname, two versions of calc() --------------------
$(B)/calc%/libcalc.so.1: libcalc/calc_v%.c libcalc/calc_v%.map
	mkdir -p $(@D)
	$(CC) $(CFLAGS) -fPIC -shared -Wl,-soname,libcalc.so.1 \
		-Wl,--version-script=libcalc/calc_v$*.map -o $@ $<
	ln -sf libcalc.so.1 $(@D)/libcalc.so

$(B)/calc_old: calc_main.c $(B)/calc1/libcalc.so.1
	$(CC) $(CFLAGS) -o $@ $< -L$(B)/calc1 -lcalc

$(B)/calc_new: calc_main.c $(B)/calc2/libcalc.so.1
	$(CC) $(CFLAGS) -o $@ $< -L$(B)/calc2 -lcalc

test: all
	./test.sh

clean:
	rm -rf $(B)
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean

.PHONY: all modules test clean
