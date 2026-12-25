#!/bin/sh
# Run the chapter 11 examples and check that they behave as the text says.
set -eu
cd "$(dirname "$0")"
B=build
fail() { echo "FAIL: $*" >&2; exit 1; }

# a 64 MiB file, written and fsync'ed: all of it stays in the page cache
$B/mkfile $B/data.bin 64
$B/pcmap $B/data.bin | head -1 | grep -q ': 16384 pages, 16384 cached (100.0%)$' \
	|| fail "pcmap: freshly written file must be cached"

# coldread: the second pass is served from the page cache
out=$($B/coldread $B/data.bin)
echo "$out" | grep -Eq '^warm +64.0 MiB .* inblock 0 KiB$' || fail "coldread: warm pass"

# readahead: sequential reads grow the window, random reads do not
out=$($B/ratrace $B/data.bin seq 200)
if echo "$out" | grep -q '^before: 0 pages cached$'; then
	echo "$out" | grep -Eq '^read page +0 -> +4 pages cached' || fail "ratrace: first window"
	echo "$out" | grep -q '(+32)$' || fail "ratrace: window must reach 32 pages"
	out=$($B/ratrace $B/data.bin rand 10)
	n=$(echo "$out" | grep -c '(+1)$')
	[ "$n" -ge 9 ] || fail "ratrace: random reads must not read ahead"
	# mmap: MADV_RANDOM turns every page into a major fault
	$B/mapread $B/data.bin random | grep -q '^16384 pages touched: 16384 major faults' \
		|| fail "mapread: random"
	out=$($B/mapread $B/data.bin normal)
	maj=$(echo "$out" | sed -E 's/.*: ([0-9]+) major.*/\1/')
	[ "$maj" -lt 100 ] || fail "mapread: read-around must avoid major faults"
else
	echo "note: POSIX_FADV_DONTNEED did not drop the file, readahead checks skipped"
fi

# dirty: write() leaves dirty pages, fsync() succeeds
out=$($B/dirty $B/dirty.bin 16 8)
echo "$out" | grep -q '^8 MiB ' || fail "dirty: step report"
echo "$out" | grep -Eq '^after fsync\(\) +[0-9.]+ ms +Dirty' || fail "dirty: fsync line"
rm -f $B/dirty.bin

# swapout: only with swap configured
if [ "$(awk '/^SwapTotal:/ {print $2}' /proc/meminfo)" -gt 0 ]; then
	out=$($B/swapout 16)
	echo "$out" | grep -Eq '^after PAGEOUT .* VmSwap +16384 KiB$' || fail "swapout: VmSwap"
	# every page i holds the byte 1 + i % 255; both rounds must read it back
	want=$(awk 'BEGIN {s = 0; for (i = 0; i < 4096; i++) s += 1 + i % 255; print s}')
	for r in 1 2; do
		echo "$out" | grep -Eq "^round $r: .*faults \\(sum $want\\)\$" \
			|| fail "swapout: data must survive round $r"
	done
else
	echo "note: no swap, swapout check skipped"
fi

# thp: without THP every 4 KiB page faults separately
out=$($B/thp 64 plain)
echo "$out" | grep -Eq '^plain 64 MiB: +1638[4-9] faults.*AnonHugePages +0 KiB' || fail "thp: plain"
if ! grep -q '\[never\]' /sys/kernel/mm/transparent_hugepage/enabled; then
	out=$($B/thp 64 huge)
	f=$(echo "$out" | sed -E 's/^huge +64 MiB: +([0-9]+) faults.*/\1/')
	[ "$f" -lt 16384 ] || fail "thp: huge pages must reduce page faults"
fi

rm -f $B/data.bin
echo "all chapter 11 examples OK"
