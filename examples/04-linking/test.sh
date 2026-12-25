#!/bin/sh
# Run the chapter 04 examples and check that they behave as the text says.
set -eu
B=build
fail() { echo "FAIL: $*" >&2; exit 1; }

[ "$($B/hello)" = "hello, linker" ] || fail hello

# sections: output, object file type, symbol kinds
[ "$($B/sections)" = "44 7 5 100" ] || fail sections
readelf -h $B/sections.o | grep -q 'REL (Relocatable file)' || fail "sections.o: not REL"
readelf -h $B/sections | grep -q 'DYN (Position-Independent' || fail "sections: not PIE"
nm $B/sections.o | grep -q ' W hook$' || fail "hook is not weak"
nm $B/sections.o | grep -q ' d file_local$' || fail "file_local is not local data"
nm $B/sections.o | grep -q ' U defined_elsewhere$' || fail "defined_elsewhere not undefined"
readelf -rW $B/sections.o | grep -q 'R_X86_64_PC32.*defined_elsewhere - 4' || fail "PC32 reloc"
$B/mini_readelf $B/sections | grep -q '^type 3, machine 62' || fail mini_readelf

# strong definition beats weak; two strong definitions do not link
$B/sections_hook | grep -q '^strong hook called$' || fail sections_hook
if cc -o $B/dup $B/sections.o $B/elsewhere.o $B/dup_def.o 2>/dev/null; then
	fail "duplicate definition linked"
fi

# pointer in data: RELATIVE relocation in PIE, none without PIE
readelf -rW $B/pointers_pie | grep -q R_X86_64_RELATIVE || fail "no RELATIVE in PIE"
! readelf -rW $B/pointers_nopie | grep -q R_X86_64_RELATIVE || fail "RELATIVE in non-PIE"
for p in pointers_pie pointers_nopie; do
	$B/$p | awk '{ sub(",", "", $3); if ($3 != $6) exit 1 }' || fail "$p: ptr != &value"
done

# static library: only the needed members are linked, order matters
[ "$($B/vec_static)" = "norm = 5" ] || fail vec_static
nm $B/vec_static | grep -q ' T vec_dot$' || fail "vec_dot not linked"
! nm $B/vec_static | grep -q vec_scale || fail "vec_scale linked"
if cc -o $B/vec_bad -L$B -lvec $B/vec_main.o -lm 2>/dev/null; then
	fail "library before object linked"
fi
[ "$($B/vec_full_static)" = "norm = 5" ] || fail vec_full_static
! readelf -l $B/vec_full_static | grep -q INTERP || fail "static binary has INTERP"

# shared library: soname, dependency on libm
export LD_LIBRARY_PATH=$B
readelf -d $B/libvec.so.1.0 | grep -q 'Library soname: \[libvec.so.1\]' || fail soname
readelf -d $B/vec_now | grep -q 'Shared library: \[libvec.so.1\]' || fail "NEEDED libvec.so.1"
[ "$($B/vec_now)" = "norm = 5" ] || fail vec_now
[ "$($B/vec_lazy)" = "norm = 5" ] || fail vec_lazy
readelf -d $B/vec_now | grep -q BIND_NOW || fail "vec_now: no BIND_NOW"
! readelf -d $B/vec_lazy | grep -q BIND_NOW || fail "vec_lazy: BIND_NOW"

# PIC: PIE object cannot be linked into a .so; -fPIC goes through the GOT
if cc -shared -o $B/libcounter_bad.so $B/counter_pie.o 2>/dev/null; then
	fail "PIE object linked into a shared library"
fi
objdump -dr $B/counter_pic.o | grep -q R_X86_64_REX_GOTPCRELX || fail "no GOTPCRELX"
objdump -d $B/libcounter_sym.so | grep -A2 '<counter_next>:' | grep -q lea || fail "no relaxation"
readelf -rW $B/counter_main | grep -q 'R_X86_64_COPY.*counter' || fail "no COPY reloc"
$B/counter_main | grep -q '^counter = 2,' || fail counter_main

# lazy binding: vec_norm slot points into our PLT before the call, into libvec after
out=$($B/got_watch_lazy)
echo "$out" | grep -q '^before vec_norm .*PLT of the executable$' || fail "lazy: bound early"
echo "$out" | grep -q '^after  vec_norm .*libvec.so.1$' || fail "lazy: not bound"
echo "$out" | grep -q '^after  __stack_chk_fail .*PLT of the executable$' || fail "lazy: stack_chk"
$B/got_watch_now | grep -q '^before vec_norm .*libvec.so.1$' || fail "now: not bound"
LD_BIND_NOW=1 $B/got_watch_lazy | grep -q '^before vec_norm .*libvec.so.1$' || fail LD_BIND_NOW

# auxv: AT_ENTRY is the entry point of the executable plus its load bias
$B/auxv | grep -q '^AT_SECURE  0$' || fail "auxv: AT_SECURE"
[ "$(LD_SHOW_AUXV=1 /bin/true | grep -c '^AT_')" -gt 10 ] || fail LD_SHOW_AUXV

# library search order
unset LD_LIBRARY_PATH
readelf -d $B/app/bin/where_runpath | grep -q RUNPATH || fail "no RUNPATH"
readelf -d $B/app/bin/where_rpath | grep -q '(RPATH)' || fail "no RPATH"
$B/app/bin/where_runpath | grep -q 'app/lib' || fail "RUNPATH: wrong lib"
LD_LIBRARY_PATH=$B/other $B/app/bin/where_runpath | grep -q 'other' || fail "RUNPATH vs LD_LIBRARY_PATH"
LD_LIBRARY_PATH=$B/other $B/app/bin/where_rpath | grep -q 'app/lib' || fail "RPATH vs LD_LIBRARY_PATH"
if $B/app/bin/where_plain >/dev/null 2>&1; then fail "where_plain found its library"; fi
[ "$(LD_TRACE_LOADED_OBJECTS=1 LD_LIBRARY_PATH=$B $B/vec_now | grep -c '=>')" -eq 3 ] || fail ldd

# interposition: the first definition in the global scope wins, -Bsymbolic binds locally
out=$($B/interpose)
[ "$(echo "$out" | grep -c 'greet() from libfirst')" -eq 2 ] || fail "interposition"
[ "$(echo "$out" | head -1)" = "constructor of libsecond" ] || fail "init order"
[ "$(echo "$out" | sed -n 3p)" = "constructor of the program" ] || fail "program ctor"
LD_LIBRARY_PATH=$B/symbolic $B/interpose | grep -q 'greet() from libsecond' || fail Bsymbolic

# dlopen: plugins load, call back into the host, need -rdynamic
out=$(cd $B && ./plugin_host ./plugin_upper.so ./plugin_count.so plugin_count.so 2>&1)
echo "$out" | grep -q '^HELLO, PLUGINS$' || fail "plugin upper"
echo "$out" | grep -q '^14 characters$' || fail "plugin count"
echo "$out" | grep -q '^\[host\] count: done$' || fail "host_log callback"
echo "$out" | grep -q 'dlopen: plugin_count.so: cannot open' || fail "dlopen without slash"
(cd $B && ./plugin_host_noexport ./plugin_upper.so 2>&1) | grep -q 'undefined symbol: host_log' \
	|| fail "plugin_host_noexport"

# LD_PRELOAD: the dynamic program is intercepted, fopen() and static programs are not
f=/etc/debian_version
[ -r $f ] || f=/etc/os-release
LD_PRELOAD=$PWD/$B/preload_open.so cat $f 2>&1 >/dev/null | grep -q "openat(\"$f\")" \
	|| fail "preload: cat not intercepted"
! LD_PRELOAD=$PWD/$B/preload_open.so $B/fopen_demo 2>&1 | grep -q 'openat(' || fail "fopen intercepted"
! LD_PRELOAD=$PWD/$B/preload_open.so $B/vec_full_static 2>&1 | grep -q preload || fail "static preloaded"

# symbol versions
LD_LIBRARY_PATH=$B/calc2 $B/calc_old | grep -q '= 20$' || fail "calc_old with v2"
LD_LIBRARY_PATH=$B/calc2 $B/calc_new | grep -q '= 30$' || fail "calc_new with v2"
LD_LIBRARY_PATH=$B/calc1 $B/calc_new 2>&1 | grep -q "version \`CALC_2.0' not found" || fail "calc_new with v1"
nm -D $B/calc2/libcalc.so.1 | grep -q 'calc@CALC_1.0' || fail "no calc@CALC_1.0"

# kernel module: an ELF relocatable file with relocations against kernel symbols
readelf -h relmod.ko | grep -q 'REL (Relocatable file)' || fail "relmod.ko: not REL"
readelf -rW relmod.ko | grep -q 'R_X86_64_PLT32.*_printk' || fail "relmod.ko: no _printk reloc"
nm relmod.ko | grep -q ' U jiffies$' || fail "relmod.ko: jiffies"

echo "examples/04-linking: all tests passed"
