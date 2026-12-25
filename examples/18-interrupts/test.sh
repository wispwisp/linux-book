#!/bin/sh
# Checks the claims of chapter 18 that can be verified without root.
set -e
B=build
LAST=$(($(nproc) - 1))

# irqtop: the table has a header and at least one IRQ with a handler.
$B/irqtop > $B/irqtop.txt
head -1 $B/irqtop.txt | grep -q 'actions'
[ "$(wc -l < $B/irqtop.txt)" -ge 2 ] || { echo "no IRQs in /sys/kernel/irq"; exit 1; }
$B/irqtop -d 300 | grep -q 'system vectors'

# softirqtop: all ten softirq vectors are listed.
$B/softirqtop -d 200 > $B/softirqtop.txt
for v in HI TIMER NET_TX NET_RX BLOCK IRQ_POLL TASKLET SCHED HRTIMER RCU; do
	grep -q " $v " $B/softirqtop.txt || { echo "missing $v"; exit 1; }
done

# loopnet: loopback datagrams are received synchronously, and NET_RX runs
# on the sender's CPU about once per datagram.
$B/loopnet $LAST 2000 > $B/loopnet.txt
grep -q 'received 2000 without waiting' $B/loopnet.txt
RX=$(awk -v c=$LAST '/NET_RX runs/ {print $(5 + c)}' $B/loopnet.txt)
[ "$RX" -ge 1800 ] || { echo "NET_RX on CPU $LAST: $RX, expected ~2000"; exit 1; }

# jitter: runs and reports gaps.
$B/jitter $LAST 0.5 > $B/jitter.txt
grep -q '^gaps:' $B/jitter.txt

cat $B/irqtop.txt $B/softirqtop.txt $B/loopnet.txt $B/jitter.txt
echo "test: OK"
