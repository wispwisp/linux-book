#!/bin/sh
# Run the chapter 10 examples and check that they behave as the text says.
set -eu
cd "$(dirname "$0")"
B=build
fail() { echo "FAIL: $*" >&2; exit 1; }

# buddy model: everything merges back into two order-3 blocks
out=$($B/buddysim)
echo "$out" | tail -1 | grep -q 'order 3: 0 8$' || fail "buddysim: final state"

# buddyfill: format only, the numbers depend on the machine
out=$($B/buddyfill 64)
echo "$out" | grep -q '^zone Normal, 64 MiB touched' || fail "buddyfill: header"
echo "$out" | grep -Eq '^after munmap .* [+-][0-9]+ MiB$' || fail "buddyfill: munmap row"

# slabgrow: format only; the growth depends on free space left in existing slabs
out=$($B/slabgrow 20000 "$B")
echo "$out" | grep -q '^20000 failed stat() calls$' || fail "slabgrow: count"
echo "$out" | grep -Eq '^per object +-?[0-9]+ bytes$' || fail "slabgrow: per object"

# chunks: n + 8 rounded up to 16, at least 32; 300000 bytes come from mmap
out=$($B/chunks)
for pair in "0 32" "1 32" "24 32" "25 48" "40 48" "41 64" "100 112" "1000 1008"; do
	set -- $pair
	echo "$out" | awk -v r="$1" -v c="$2" '$1 == r && $3 == c {ok = 1} END {exit !ok}' \
		|| fail "chunks: request $1"
done
echo "$out" | grep -Eq '^300000 +0x[0-9a-f]+ +[0-9]+ +-M-' || fail "chunks: mmap chunk"

# tcache: 16 cached blocks come back LIFO, the rest in address order
out=$($B/tcache)
echo "$out" | grep -q '== p\[0\]$' || fail "tcache: safe-linking"
echo "$out" | grep -qx 'reuse order: 15 14 13 12 11 10 9 8 7 6 5 4 3 2 1 0 16 17 18 19' \
	|| fail "tcache: reuse order"
out=$(GLIBC_TUNABLES=glibc.malloc.tcache_count=0 $B/tcache)
echo "$out" | grep -qx 'reuse order: 0 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19' \
	|| fail "tcache: no tcache"

# threshold: the dynamic mmap threshold moves 200K and 1M into the heap, not 64M
out=$($B/threshold)
for re in '^malloc\(200K\) #1 .* mmap ' '^malloc\(200K\) #2 .* heap ' \
	  '^malloc\(1M\) .* mmap ' '^malloc\(1M\) after free .* heap ' \
	  '^malloc\(64M\) .* mmap ' '^malloc\(64M\) after free .* mmap '; do
	echo "$out" | grep -Eq "$re" || fail "threshold: $re"
done

# arenas: one arena per thread by default, at most 2 with arena_max=2
out=$($B/arenas)
[ "$(echo "$out" | grep -c 'arena heap at')" -eq 8 ] || fail "arenas: default"
out=$(GLIBC_TUNABLES=glibc.malloc.arena_max=2 $B/arenas)
[ "$(echo "$out" | grep 'arena heap at' | awk '{print $NF}' | sort -u | wc -l)" -le 1 ] \
	|| fail "arenas: arena_max=2"
out=$(GLIBC_TUNABLES=glibc.mem.decorate_maps=1 $B/arenas maps)
echo "$out" | grep -q 'glibc: malloc arena' || fail "arenas: maps"

# trim: RSS stays after free(), drops after malloc_trim(), heap shrinks at the end
out=$($B/trim)
rss() { echo "$out" | grep "^$1" | sed 's/.*VmRSS= *\([0-9]*\) kB.*/\1/'; }
rss_free=$(rss 'after free() of all')
rss_trim=$(rss 'after malloc_trim')
[ "$rss_free" -gt 90000 ] || fail "trim: RSS after free $rss_free"
[ "$rss_trim" -lt 20000 ] || fail "trim: RSS after malloc_trim $rss_trim"
echo "$out" | grep -Eq '^after free\(\) of the last one +heap= +[0-9]{3} KiB' || fail "trim: brk"

# promise: only meaningful in the default heuristic overcommit mode
if [ "$(cat /proc/sys/vm/overcommit_memory)" = 0 ]; then
	out=$($B/promise)
	echo "$out" | grep -q '^malloc(RAM + swap + 1G) .*(nil)' || fail "promise: huge"
	[ "$(echo "$out" | grep -c '#[0-9] .*-> 0x')" -eq 8 ] || fail "promise: 8 grants"
fi

# module: built for the running kernel
[ "$(modinfo -F vermagic allocmod.ko | cut -d' ' -f1)" = "$(uname -r)" ] || fail "allocmod: vermagic"

echo "test: OK"
