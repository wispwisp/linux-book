#!/bin/sh
# Run the chapter 14 examples and check that they behave as the text says.
set -eu
cd "$(dirname "$0")"
B=build
fail() { echo "FAIL: $*" >&2; exit 1; }
has() { echo "$1" | grep -q -- "$2" || fail "$3: expected '$2' in: $1"; }

# names: inode outlives its names while open
out=$($B/names)
has "$out" 'stat(b): ino=[0-9]* nlink=2' names
has "$out" '"a (deleted)" ino=[0-9]* nlink=0' names
has "$out" 'read() still works: 6 bytes' names
has "$out" 'linkat() to bring it back: No such file or directory' names
has "$out" '"#[0-9]* (deleted)" ino=[0-9]* nlink=0' names
has "$out" 'stat(d): ino=[0-9]* nlink=1' names
has "$out" '"e" ino=[0-9]* nlink=1' names

# negdent: each failed lookup leaves one negative dentry
out=$($B/negdent 20000)
echo "$out" | grep -Eq 'nr_negative .*\(\+(19[0-9]{3}|2[0-9]{4})\)' || fail "negdent: $out"

# fdtable: lowest free number, shared offsets, close-on-exec in the table
out=$($B/fdtable)
has "$out" 'open x3 -> 3 4 5' fdtable
has "$out" 'close(4), open -> 4' fdtable
has "$out" 'pos(3)=5 pos(dup 6)=5 pos(other open 4)=0' fdtable
has "$out" 'parent sees pos=10' fdtable
has "$out" 'fdinfo 7:  pos: 0  flags: 02102001' fdtable
has "$out" 'fdinfo 8:  pos: 0  flags: 0102001' fdtable

# fdsize: the table doubles, RLIMIT_NOFILE caps the numbers
out=$($B/fdsize)
has "$out" 'open() = 64: FDSize 64 -> 128' fdsize
has "$out" 'open() = 256: FDSize 256 -> 512' fdsize
has "$out" 'dup2(0, 5000) = 5000: FDSize=8192' fdsize
has "$out" 'open(): Too many open files' fdsize
has "$out" 'after close(10), open() = 10' fdsize

# resolve: RESOLVE_* flags of openat2()
out=$($B/resolve)
has "$out" 'RESOLVE_CACHED, cold missing name .*Resource temporarily unavailable' resolve
has "$out" 'RESOLVE_CACHED, after one stat() .*No such file or directory' resolve
has "$out" 'RESOLVE_CACHED, existing file .*-> ok' resolve
has "$out" 'RESOLVE_NO_SYMLINKS .*Too many levels of symbolic links' resolve
has "$out" 'RESOLVE_NO_MAGICLINKS .*Too many levels of symbolic links' resolve
has "$out" 'RESOLVE_BENEATH .*\.\./resolve.d/file .*Invalid cross-device link' resolve
has "$out" 'RESOLVE_IN_ROOT, absolute .*/file .*-> ok' resolve
has "$out" 'RESOLVE_IN_ROOT, escape by \.\. .*-> ok' resolve
has "$out" 'RESOLVE_NO_XDEV .*Invalid cross-device link' resolve

# symloop: at most 40 symlinks per lookup
out=$($B/symloop)
has "$out" 'open(l40): 40 symlinks to follow -> ok' symloop
has "$out" 'open(l41): 41 symlinks to follow -> Too many levels' symloop
has "$out" 'open(loop-a): .*Too many levels' symloop

# walkcost: runs and reports every depth
out=$($B/walkcost)
has "$out" '^64 ' walkcost
has "$out" 'faccessat(fd of depth 63' walkcost

# rwpath: checks in vfs_read() and the /proc/self/io counters
out=$($B/rwpath)
has "$out" 'read(/dev/zero, 100)    syscr +11  rchar +10[0-9][0-9]' rwpath
echo "$out" | grep -Eq 'read\(/dev/null, 100\) +syscr \+11  rchar \+[0-9]{2,3}$' || fail "rwpath null: $out"
has "$out" 'O_WRONLY file .*Bad file descriptor' rwpath
has "$out" 'O_PATH file .*Bad file descriptor' rwpath
has "$out" 'directory .*Is a directory' rwpath
has "$out" 'f_pos still 0' rwpath
has "$out" 'lseek(pipe) .*Illegal seek' rwpath
has "$out" 'pread(pipe) .*Illegal seek' rwpath

# mntinfo: listmount/statmount/statx agree on the mount tree
out=$($B/mntinfo)
echo "$out" | grep -Eq ' (overlay|ext4|btrfs|xfs|tmpfs) .* /$' || fail "mntinfo root: $out"
has "$out" ' proc .* /proc$' mntinfo
out=$($B/mntinfo /proc/self/status)
has "$out" ' proc .* /proc$' "mntinfo /proc/self/status"

echo "all chapter 14 tests passed"
