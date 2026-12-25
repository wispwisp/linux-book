#!/bin/sh
# Run the chapter 02 examples and check that they behave as the text says.
set -eu
B=build
fail() { echo "FAIL: $*" >&2; exit 1; }

# gen_init_cpio + our reader: four entries, /init is a regular 0755 file
out=$($B/cpio_ls $B/initramfs.cpio)
echo "$out" | grep -q '^  100755 .* init$' || fail "cpio_ls: no /init"
echo "$out" | grep -q '(4 entries)' || fail "cpio_ls: entry count"
# an uncompressed archive followed by a compressed one, like a real initrd
{ cat $B/initramfs.cpio; gzip -c $B/initramfs.cpio; } > $B/multi.img
$B/cpio_ls $B/multi.img | grep -q 'gzip-compressed data' || fail "cpio_ls: gzip member"

# an orphan is adopted by the nearest child subreaper
out=$($B/subreaper)
parent=$(echo "$out" | sed -n 's/^parent: *pid=\([0-9]*\).*/\1/p')
echo "$out" | grep -q "^grandchild: pid=[0-9]* ppid=$parent\$" || fail "subreaper: ppid"
echo "$out" | grep -q 'reaped pid=[0-9]* status=42' || fail "subreaper: reap"

# the root disk image is ext4 and contains /sbin/init
file $B/root.img | grep -q 'ext4 filesystem' || fail "root.img: not ext4"
debugfs -R 'stat /sbin/init' $B/root.img 2>/dev/null | grep -q 'Type: regular' \
	|| fail "root.img: no /sbin/init"

# the example unit file has no errors
if command -v systemd-analyze >/dev/null; then
	out=$(systemd-analyze verify ./boot-hello.service 2>&1)
	[ -z "$out" ] || fail "boot-hello.service: $out"
fi

# bzImage header: only if a kernel image is readable
K=${BZIMAGE:-}
[ -n "$K" ] || for f in /boot/vmlinuz-$(uname -r) $B/pkg/boot/vmlinuz-*; do
	[ -r "$f" ] && { K=$f; break; }
done
if [ -n "$K" ] && [ -r "$K" ]; then
	out=$($B/bzimage_info "$K")
	echo "$out" | grep -q '^MZ signature *yes$' || fail "bzimage_info: MZ"
	echo "$out" | grep -q '^boot protocol *2\.[0-9][0-9]$' || fail "bzimage_info: protocol"
	echo "$out" | grep -q '^payload .*\(gzip\|zstd\|xz\|lz4\)$' || fail "bzimage_info: payload"
else
	echo "bzimage_info: no readable bzImage, skipped"
fi
echo "02-boot: all tests passed"
