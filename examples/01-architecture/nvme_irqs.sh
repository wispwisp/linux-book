#!/bin/sh
# Print the total number of interrupts handled for all NVMe queues.
total=0
for d in /sys/kernel/irq/*; do
	case "$(cat "$d/actions" 2>/dev/null)" in
	nvme*) n=$(tr ',' '\n' < "$d/per_cpu_count" | awk '{ s += $1 } END { print s }')
	       total=$((total + n)) ;;
	esac
done
echo "$total"
