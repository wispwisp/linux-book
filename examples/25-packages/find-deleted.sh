#!/bin/sh
# List processes that still map files which have been deleted or replaced
# (what needrestart/checkrestart look for after a package upgrade).
# Usage: ./find-deleted.sh [PATH-PREFIX]   (default: any path)
prefix=${1:-/}
for m in /proc/[0-9]*/maps; do
	pid=${m#/proc/}
	pid=${pid%/maps}
	# field 6 is the path; " (deleted)" is appended by the kernel (d_path)
	awk -v p="$prefix" -v pid="$pid" '
		/ \(deleted\)$/ && index($6, p) == 1 && !seen[$6]++ {
			getline comm < ("/proc/" pid "/comm")
			print pid, comm, $6
		}' "$m" 2> /dev/null
done
