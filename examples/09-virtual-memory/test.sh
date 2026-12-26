#!/usr/bin/env bash
# Checks that the examples behave as described in chapter 09.
set -euo pipefail
cd "$(dirname "$0")"
B=build
fail() { echo "FAIL: $*" >&2; exit 1; }

# sameaddr: same virtual address, different values after fork
out=$($B/sameaddr)
c=$(echo "$out" | sed -n 's/^child : &value=\(0x[0-9a-f]*\) value=2$/\1/p')
p=$(echo "$out" | sed -n 's/^parent: &value=\(0x[0-9a-f]*\) value=1$/\1/p')
[ -n "$c" ] && [ "$c" = "$p" ] || fail "sameaddr: $out"
echo "sameaddr ok"

# faultinfo: error codes and si_code for each kind of bad access
out=$($B/faultinfo)
echo "$out" | grep -q '^read NULL+16 #PF err=0x04 .*SEGV_MAPERR addr=0x10$' || fail "faultinfo: null"
echo "$out" | grep -q '^write r/o    #PF err=0x07 .*SEGV_ACCERR' || fail "faultinfo: r/o"
echo "$out" | grep -q '^read none    #PF err=0x04 .*SEGV_ACCERR' || fail "faultinfo: none"
echo "$out" | grep -q '^exec data    #PF err=0x15 .*SEGV_ACCERR' || fail "faultinfo: exec"
echo "$out" | grep -q '^read kernel  #PF err=0x05 .*SEGV_MAPERR addr=0xffffffff81000000$' \
	|| fail "faultinfo: kernel"
echo "$out" | grep -q '^noncanonical trap=13 .*SI_KERNEL   addr=(nil)$' || fail "faultinfo: #GP"
echo "faultinfo ok"

# vsplit: index arithmetic
out=$($B/vsplit 0x00007f3a1c2d5a18)
echo "$out" | grep -q 'pgd=254 pud=232 pmd=225 pte=213 off=0xa18$' || fail "vsplit: $out"
$B/vsplit | grep -q '^stack .* pgd=255 ' || fail "vsplit: stack not in pgd 255"
echo "vsplit ok"

# ptcost: dense touch costs ~one PTE table, sparse one table per page
pte() { echo "$1" | sed -n "s/^$2 .*VmPTE:[[:space:]]*\([0-9]*\) kB$/\1/p"; }
out=$($B/ptcost)
d=$(( $(pte "$out" after) - $(pte "$out" before) ))
out=$($B/ptcost sparse)
s=$(( $(pte "$out" after) - $(pte "$out" before) ))
[ "$d" -le 16 ] && [ "$s" -ge 2048 ] || fail "ptcost: dense +$d kB, sparse +$s kB"
echo "ptcost ok"

# tlbbench: THP really used for the huge variant (timings are not checked)
$B/tlbbench 8 huge | grep -qv 'AnonHugePages= *0 kB' || fail "tlbbench: no THP"
$B/tlbbench 8 | grep -q 'AnonHugePages=      0 kB' || fail "tlbbench: THP in 4k mode"
echo "tlbbench ok"

# layout: the named anonymous mapping, heap, stack and vdso are in maps
out=$($B/layout)
for n in '\[anon:demo\]' '\[heap\]' '\[stack\]' '\[vdso\]'; do
	echo "$out" | grep -q "$n" || fail "layout: no $n"
done
echo "layout ok"

# vmasplit: 1 VMA -> 3 VMAs -> 1 VMA -> 2 VMAs
out=$($B/vmasplit)
counts=$(echo "$out" | awk '/^after/{if (n) printf "%d ", n; n=0; next} {n++} END{printf "%d", n}')
[ "$counts" = "1 3 1 2" ] || fail "vmasplit: $counts"
echo "vmasplit ok"

# demand: read faults keep RSS, write faults add 64 MiB, rewrite is free
out=$($B/demand)
echo "$out" | grep -q '^read every page .*minflt +16384$' || fail "demand: read"
echo "$out" | grep -q '^write every page .*minflt +16384$' || fail "demand: write"
echo "$out" | grep -q '^write again .*minflt +0$' || fail "demand: again"
r1=$(echo "$out" | sed -n 's/^read every page *VmRSS= *\([0-9]*\) kB.*/\1/p')
r2=$(echo "$out" | sed -n 's/^write every page *VmRSS= *\([0-9]*\) kB.*/\1/p')
[ $((r2 - r1)) -ge 65536 ] && [ $((r2 - r1)) -lt 66000 ] || fail "demand: RSS $r1 -> $r2"
echo "demand ok"

# filefault: major faults on a cold cache, fault-around on a warm one, COW
out=$($B/filefault $B/ff.dat)
echo "$out" | grep -q '^cold cache, MADV_RANDOM .*majflt +4096$' || fail "filefault: cold"
echo "$out" | grep -q '^warm cache, fault-around *minflt +256 *majflt +0$' || fail "filefault: warm"
echo "$out" | awk '/^read after MAP_POPULATE/ { for (i = 1; i <= NF; i++) if ($i == "minflt") ok = ($(i+1) + 0 < 16) } END { exit !ok }' || fail "filefault: populate"
echo "$out" | grep -q '^private rw: write (COW) *minflt +4096 ' || fail "filefault: cow"
echo "filefault ok"

# sigbus: SIGBUS past EOF inside the mapping, SIGSEGV past the mapping
out=$($B/sigbus $B/sb.dat)
echo "$out" | grep -A1 '^offset 4000' | grep -q 'ok' || fail "sigbus: 4000"
echo "$out" | grep -A1 '^offset 4096' | grep -q 'SIGBUS si_code=2' || fail "sigbus: 4096"
echo "$out" | grep -A1 '^offset 8192' | grep -q 'SIGSEGV si_code=1' || fail "sigbus: 8192"
echo "sigbus ok"

# overcommit: only the mapping larger than RAM + swap is refused
out=$($B/overcommit)
if [ "$(cat /proc/sys/vm/overcommit_memory)" = 0 ]; then
	[ "$(echo "$out" | grep -c ' ok')" = 4 ] || fail "overcommit: $out"
	echo "$out" | grep -q '^rw, RAM + swap + 1 GiB *Cannot allocate memory' \
		|| fail "overcommit: big mapping"
fi
echo "overcommit ok"

# mapkinds: semantics of the four kinds of mappings
out=$($B/mapkinds $B/mk.dat)
echo "$out" | grep -q "private anon  parent sees 'P'" || fail "mapkinds: private anon"
echo "$out" | grep -q "shared anon   parent sees 'C'" || fail "mapkinds: shared anon"
echo "$out" | grep -q "private file  parent sees 'F', file has 'F'" || fail "mapkinds: private file"
echo "$out" | grep -q "shared file   parent sees 'C', file has 'C'" || fail "mapkinds: shared file"
echo "mapkinds ok"

# pagemap: present/exclusive/file bits in the expected places
out=$($B/pagemap)
echo "$out" | grep -q '^anon, untouched  *00' || fail "pagemap: untouched"
echo "$out" | grep -q '^anon, after read .* present soft-dirty' || fail "pagemap: read"
echo "$out" | grep -q '^anon, after write .* present exclusive' || fail "pagemap: write"
echo "$out" | grep -q '^child: after fork .* present soft-dirty' || fail "pagemap: fork"
echo "$out" | grep -q '^child: after write (COW) .* present exclusive' || fail "pagemap: cow"
echo "$out" | grep -q '^libc code (printf) .* file/shared' || fail "pagemap: file"
echo "$out" | grep -q '^after clear_refs .* exclusive  pfn' || fail "pagemap: clear_refs"
echo "pagemap ok"
