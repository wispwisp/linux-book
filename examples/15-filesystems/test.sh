#!/bin/sh
# Run the chapter 15 examples and check that they behave as the text says.
set -eu
cd "$(dirname "$0")"
B=build
fail() { echo "FAIL: $*" >&2; exit 1; }
has() { echo "$1" | grep -q -- "$2" || fail "$3: expected '$2' in: $1"; }

# mkimg.sh + ext4walk: the on-disk structures described in the text
./mkimg.sh > /dev/null
IMG=$B/fs.img
out=$($B/ext4walk $IMG)
has "$out" 'magic 0xEF53, block size 4096, inode size 256, descriptor size 64' ext4walk
has "$out" '3 groups: 32768 blocks and 27312 inodes per group, journal inode 8' ext4walk
has "$out" 'group 0: block bitmap 41, inode bitmap 44, inode table 47' ext4walk
has "$out" 'group 2: block bitmap 43, inode bitmap 46, inode table 3461' ext4walk
out=$($B/ext4walk $IMG /etc/hostname)
has "$out" '+56: ino 16 rec_len 12 name_len 3 type 2 "etc"' "ext4walk hostname"
has "$out" 'ino 17 rec_len 4060 name_len 8 type 1 "hostname"' "ext4walk hostname"
has "$out" 'extent: logical 0-0 -> physical 5295-5295' "ext4walk hostname"
out=$($B/ext4walk $IMG /data/big)
has "$out" 'extent: logical 0-73 -> physical 5207-5280 (74 blocks)' "ext4walk big"
out=$($B/ext4walk $IMG /data/sparse)
has "$out" 'header: entries 1, max 4, depth 1' "ext4walk sparse"
has "$out" 'header: entries 12, max 340, depth 0' "ext4walk sparse"
has "$out" 'i_blocks 104' "ext4walk sparse"
out=$($B/ext4walk $IMG /link)
has "$out" 'fast symlink, target stored in i_block: "etc/hostname"' "ext4walk link"
out=$($B/ext4walk $IMG /many/file-with-a-long-name-77)
has "$out" 'block 0 (phys 5296): 2 entries, 0 empty' "ext4walk htree"
has "$out" 'type 1 "file-with-a-long-name-77"' "ext4walk htree"
$B/ext4walk $IMG /etc/nothing 2>&1 | grep -q 'No such file' || fail "ext4walk ENOENT"
# debugfs agrees with ext4walk
debugfs -R 'bmap /etc/hostname 0' $IMG 2>/dev/null | grep -qx 5295 || fail "debugfs bmap"

# journal: a committed transaction is replayed, one without commit is not
./mkimg.sh > /dev/null
(printf 'MYHOST\n'; head -c 4089 /dev/zero) > $B/blk1
yes 'EXT4 DATA BLOCK' | head -c 4096 > $B/blk2
printf 'jo\njw -b 5295 %s\njw -b 5207 -c %s\njc\n' $B/blk1 $B/blk2 |
    debugfs -w -f - $IMG > /dev/null 2>&1
out=$(debugfs -R logdump $IMG 2>/dev/null)
has "$out" 'Found expected sequence 1, type 2 (commit block) at block 3' logdump
has "$out" 'Found expected sequence 2, type 1 (descriptor block) at block 4' logdump
e2fsck -fy $IMG 2>&1 | grep -q 'recovering journal' || fail "e2fsck did not recover"
debugfs -R 'cat /etc/hostname' $IMG 2>/dev/null | grep -qx MYHOST || fail "replay"
debugfs -R 'cat /data/big' $IMG 2>/dev/null | head -1 | grep -qx 'ext4 data block' ||
    fail "uncommitted transaction replayed"

# delalloc: only meaningful on ext4 with delayed allocation
if [ "$(stat -f -c %t .)" = ef53 ]; then
    out=$($B/delalloc)
    has "$out" 'length  262144  delalloc unknown last' delalloc
    has "$out" 'length 1048576  unwritten last' delalloc
fi

# procread: procfs files have no size, seq_file returns at most a page per read()
out=$($B/procread /proc/self/status)
has "$out" 'fs magic 0x9fa0, .* size 0, blocks 0' procread
out=$($B/procread /proc/kallsyms)
echo "$out" | sed -n 2p | grep -Eq '^read\(1048576\):( [1-4][0-9]{3}){12} \.\.\. 0$' ||
    fail "procread kallsyms: $out"
out=$($B/procread /sys/kernel/mm/transparent_hugepage/enabled)
has "$out" 'fs magic 0x62656572, .* size 4096, blocks 0' "procread sysfs"

# tmpfsdemo: pages appear on write/fault/fallocate and vanish on last close
if [ "$(stat -f -c %t /dev/shm 2>/dev/null)" = 1021994 ]; then
    out=$($B/tmpfsdemo)
    has "$out" 'ftruncate(1 GiB) .* st_blocks      0  tmpfs used     +0 blocks' tmpfsdemo
    has "$out" 'pread(1 MiB in a hole): zeros .* st_blocks      0' tmpfsdemo
    has "$out" 'pwrite(8 MiB at 0) .* st_blocks  16384  tmpfs used  +2048 blocks' tmpfsdemo
    has "$out" 'fallocate(4 MiB at 100 MiB) .* st_blocks  24576' tmpfsdemo
    has "$out" 'store to mmap at 200 MiB .* st_blocks  24584' tmpfsdemo
    has "$out" 'data ranges (SEEK_DATA/SEEK_HOLE): \[0 KiB, 8192 KiB) \[204800 KiB, 204804 KiB)' tmpfsdemo
    has "$out" 'munmap() + close()                 tmpfs used +0 blocks' tmpfsdemo
fi

echo "all chapter 15 tests passed"
