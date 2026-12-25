#!/bin/sh
# Build a small process tree and look at it three ways.
sleep 30 &
( sleep 31 & sleep 32 ) &
sleep 0.3
pstree -p $$
echo "children of $$: $(cat /proc/$$/task/$$/children)"
ps -o pid,ppid,stat,comm --forest -s $$
pkill -s $$ sleep
wait
