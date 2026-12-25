#!/bin/sh
# Read the same file through the page cache and around it (O_DIRECT),
# and count NVMe interrupts during each read.
set -eu
f=${1:-build/big.bin}
[ -f "$f" ] || dd if=/dev/urandom of="$f" bs=1M count=256 status=none
cat "$f" > /dev/null	# make sure the file is in the page cache

for mode in cached direct; do
	flag=
	[ "$mode" = direct ] && flag=iflag=direct
	before=$(./nvme_irqs.sh)
	t=$(dd if="$f" of=/dev/null bs=1M $flag 2>&1 | awk -F', ' 'END { print $3 }')
	after=$(./nvme_irqs.sh)
	printf '%-7s 256 MiB in %-8s NVMe interrupts: %d\n' "$mode" "$t" $((after - before))
done
